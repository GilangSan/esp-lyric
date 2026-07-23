#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDRESS 0x3C

#define SDA_PIN 8
#define SCL_PIN 9

#define BTN_PREV 2
#define BTN_PLAY 3
#define BTN_NEXT 4

unsigned long lastBtnPress = 0;

#define MAX_LYRICS 300
#define SCROLL_SPEED 2
#define SCROLL_DELAY_MS 2000

const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

const char* LRCLIB_HOST = "lrclib.net";
const int LRCLIB_PORT = 443;

struct LyricLine {
  float time;
  String text;
};

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
LyricLine lyrics[MAX_LYRICS];
int lyricCount = 0;

unsigned long playbackStart = 0;
bool playing = false;
bool paused = false;
unsigned long pauseOffset = 0;

String currentTrack = "";
String currentArtist = "";
String currentAlbum = "";
float currentDuration = 0;

int currentLineIndex = -1;
int scrollOffset = 0;
unsigned long lastScrollMove = 0;
unsigned long lastDisplayUpdate = 0;

// SSL verification disabled for LRCLIB (uses ECC certs not supported by ESP32 mbedTLS)

void showSplash(const char* line1, const char* line2, const char* line3) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  if (line1) { display.println(line1); }
  if (line2) { display.println(line2); }
  if (line3) { display.println(line3); }
  display.display();
}

void showError(const char* msg) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, SCREEN_HEIGHT / 2 - 8);
  display.println(msg);
  display.display();
}

String urlEncode(String str) {
  String encoded = "";
  for (size_t i = 0; i < str.length(); i++) {
    char c = str.charAt(i);
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      encoded += c;
    } else if (c == ' ') {
      encoded += '+';
    } else {
      char hex[4];
      snprintf(hex, sizeof(hex), "%%%02X", (unsigned char)c);
      encoded += hex;
    }
  }
  return encoded;
}

int parseTime(const char* ts) {
  int mm = 0, ss = 0, cs = 0;
  if (sscanf(ts, "%d:%d.%d", &mm, &ss, &cs) >= 2) {
    return mm * 60 + ss;
  }
  return 0;
}

int parseSyncedLyrics(const String& synced) {
  lyricCount = 0;
  int pos = 0;
  while (pos < (int)synced.length() && lyricCount < MAX_LYRICS) {
    int bracketStart = synced.indexOf('[', pos);
    if (bracketStart < 0) break;
    int bracketEnd = synced.indexOf(']', bracketStart);
    if (bracketEnd < 0) break;

    String tsStr = synced.substring(bracketStart + 1, bracketEnd);
    int lineStart = bracketEnd + 1;
    int lineEnd = synced.indexOf('\n', lineStart);
    if (lineEnd < 0) lineEnd = synced.length();

    String text = synced.substring(lineStart, lineEnd);
    text.trim();

    if (text.length() > 0) {
      lyrics[lyricCount].time = parseTime(tsStr.c_str());
      lyrics[lyricCount].text = text;
      lyricCount++;
    }
    pos = lineEnd + 1;
  }
  return lyricCount;
}

bool fetchLyricsSearch(const String& query) {
  showSplash("Searching...", query.c_str(), "");

  if (WiFi.status() != WL_CONNECTED) {
    showError("WiFi not connected");
    return false;
  }

  int trackId = -1;
  {
    String searchUrl = "https://" + String(LRCLIB_HOST) + "/api/search?q=" + urlEncode(query);
    WiFiClientSecure searchClient;
    searchClient.setInsecure();
    HTTPClient searchHttp;
    searchHttp.setTimeout(10000);
    
    if (searchHttp.begin(searchClient, searchUrl)) {
      searchHttp.addHeader("User-Agent", "ESP32-LyricDisplay v1.0");
      int httpCode = searchHttp.GET();
      if (httpCode > 0 && httpCode == HTTP_CODE_OK) {
        if (searchHttp.getStream().find("\"id\":")) {
          trackId = searchHttp.getStream().parseInt();
        }
      } else {
        showError(String("HTTP " + String(httpCode)).c_str());
        return false;
      }
      searchHttp.end();
    } else {
      showError("HTTP search fail");
      return false;
    }
    // searchClient is destroyed here, cleanly closing the aborted socket
  }

  if (trackId == -1) {
    showError("Not found");
    return false;
  }
  
  delay(300);

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(10000);
  
  String getUrl = "https://" + String(LRCLIB_HOST) + "/api/get/" + String(trackId);
  if (!http.begin(client, getUrl)) {
    showError("HTTP begin fail");
    return false;
  }

  http.addHeader("User-Agent", "ESP32-LyricDisplay v1.0");
  int httpCode = http.GET();

  if (httpCode <= 0 || httpCode != HTTP_CODE_OK) {
    String err = "HTTP " + String(httpCode);
    showError(err.c_str());
    http.end();
    return false;
  }

  StaticJsonDocument<200> filter;
  filter["trackName"] = true;
  filter["artistName"] = true;
  filter["duration"] = true;
  filter["syncedLyrics"] = true;
  filter["plainLyrics"] = true;

  DynamicJsonDocument doc(8192);
  DeserializationError error = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();

  if (error) {
    showError("JSON parse error");
    return false;
  }

  const char* track = doc["trackName"];
  const char* artist = doc["artistName"];
  currentDuration = doc["duration"] | 0;

  const char* synced = doc["syncedLyrics"];
  if (!synced || strlen(synced) == 0) {
    const char* plain = doc["plainLyrics"];
    if (plain && strlen(plain) > 0) {
      showError("No synced lyrics");
    } else {
      showError("Instrumental track");
    }
    return false;
  }

  parseSyncedLyrics(String(synced));

  playing = true;
  paused = false;
  pauseOffset = 0;
  playbackStart = millis();
  currentLineIndex = -1;

  currentTrack = track ? String(track) : "";
  currentArtist = artist ? String(artist) : "";

  Serial.printf("Playing: %s - %s\n", currentTrack.c_str(), currentArtist.c_str());
  return lyricCount > 0;
}

int findCurrentLine(float elapsed) {
  int idx = -1;
  for (int i = 0; i < lyricCount; i++) {
    if (elapsed >= lyrics[i].time) {
      idx = i;
    }
  }
  return idx;
}

void renderDisplay() {
  if (!playing || lyricCount == 0) return;

  unsigned long now = millis();
  if (now - lastDisplayUpdate < 80) return;
  lastDisplayUpdate = now;

  float elapsed = paused ? pauseOffset / 1000.0 : (now - playbackStart) / 1000.0;
  int idx = findCurrentLine(elapsed);

  // Stop I2C traffic (which pulses the built-in LED on GPIO8) if the lyric line hasn't changed
  if (idx == currentLineIndex) {
    return; // Do nothing, screen is already correct
  }
  
  currentLineIndex = idx;
  display.clearDisplay();

  // Draw Header (Track - Artist)
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  String headerInfo = currentTrack + " - " + currentArtist;
  if (headerInfo.length() > 21) {
    headerInfo = headerInfo.substring(0, 21);
  }
  display.print(headerInfo);
  display.drawLine(0, 9, 128, 9, SSD1306_WHITE);
  
  if (idx >= 0 && idx < lyricCount) {
    display.setTextWrap(false);
    
    String text = lyrics[idx].text;
    int maxChars = 21; 
    String lines[6];
    int lineCount = 0;
    
    String currentLine = "";
    int start = 0;
    while (start < text.length()) {
      int spaceIdx = text.indexOf(' ', start);
      String word = "";
      if (spaceIdx == -1) {
        word = text.substring(start);
        start = text.length();
      } else {
        word = text.substring(start, spaceIdx);
        start = spaceIdx + 1;
      }
      
      if (currentLine.length() == 0) {
        currentLine = word;
      } else if (currentLine.length() + 1 + word.length() <= maxChars) {
        currentLine += " " + word;
      } else {
        if (lineCount < 6) lines[lineCount++] = currentLine;
        currentLine = word;
      }
    }
    if (currentLine.length() > 0 && lineCount < 6) {
      lines[lineCount++] = currentLine;
    }
    
    // Y-Offset to account for header (10 pixels)
    int availHeight = SCREEN_HEIGHT - 10;
    int totalHeight = lineCount * 12; 
    int startY = 10 + (availHeight - totalHeight) / 2;
    if (startY < 12) startY = 12;
    
    for (int i = 0; i < lineCount; i++) {
      String line = lines[i];
      line.trim();
      
      int pxWidth = line.length() * 6;
      int x = (SCREEN_WIDTH - pxWidth) / 2;
      if (x < 0) x = 0;
      
      display.setCursor(x, startY + (i * 12));
      display.print(line);
    }
  }

  display.display();
}

void showHelp() {
  Serial.println(F("=== Lyric Display Commands ==="));
  Serial.println(F("search <query>  (e.g., search Iqro Raim Laode)"));
  Serial.println(F("pause"));
  Serial.println(F("resume"));
  Serial.println(F("restart"));
  Serial.println(F("lyrics  - dump parsed lyrics"));
  Serial.println(F("help"));
  Serial.println(F("=============================="));
}

void processSerial() {
  if (!Serial.available()) return;

  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  if (cmd.length() == 0) return;

  if (cmd == "help") {
    showHelp();
    return;
  }

  if (cmd == "pause") {
    if (playing && !paused) {
      paused = true;
      pauseOffset = millis() - playbackStart;
      currentLineIndex = -1; // Force screen to redraw the lyric once in paused state
    }
    return;
  }

  if (cmd.startsWith("resume")) {
    if (playing) {
      float pos = 0;
      String rest = cmd.substring(6);
      rest.trim();
      if (rest.length() > 0) pos = rest.toFloat();
      
      paused = false;
      if (pos > 0) {
         playbackStart = millis() - (pos * 1000.0);
      } else {
         playbackStart = millis() - pauseOffset;
      }
      
      // Do not delay when resuming to maintain exact sync
      display.clearDisplay();
    }
    return;
  }

  if (cmd == "restart") {
    if (playing) {
      playbackStart = millis();
      paused = false;
      pauseOffset = 0;
      currentLineIndex = -1;
      scrollOffset = 0;
    }
    return;
  }

  if (cmd == "lyrics") {
    Serial.printf("Total lyrics: %d\n", lyricCount);
    for (int i = 0; i < lyricCount; i++) {
      Serial.printf("[%06.2f] %s\n", lyrics[i].time, lyrics[i].text.c_str());
    }
    return;
  }

  if (cmd.startsWith("search ")) {
    String rest = cmd.substring(7);
    rest.trim();
    if (rest.length() == 0) return;
    
    String query = rest;
    float startPos = 0;
    
    int pipeIdx = rest.lastIndexOf('|');
    if (pipeIdx > 0) {
      query = rest.substring(0, pipeIdx);
      startPos = rest.substring(pipeIdx + 1).toFloat();
    }
    
    Serial.printf("Searching: %s at %.2f\n", query.c_str(), startPos);
    unsigned long fetchStart = millis();
    if (fetchLyricsSearch(query)) {
       unsigned long fetchTime = millis() - fetchStart;
       float realPos = startPos + (fetchTime / 1000.0);
       playbackStart = millis() - (realPos * 1000.0);
       paused = false;
    }
    return;
  }

  Serial.printf("Unknown: %s\n", cmd.c_str());
}

void setup() {
  Serial.begin(115200);
  for (int i = 0; i < 30 && !Serial; i++) delay(100);

  Wire.begin(SDA_PIN, SCL_PIN);
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS)) {
    Serial.println(F("SSD1306 init failed"));
    for (;;);
  }

  pinMode(BTN_PREV, INPUT_PULLUP);
  pinMode(BTN_PLAY, INPUT_PULLUP);
  pinMode(BTN_NEXT, INPUT_PULLUP);

  showSplash("Lyric Display", "Connecting WiFi...", "");

  Serial.println();
  Serial.println(F("=== Lyric Display for SSD1306 ==="));
  Serial.print(F("Connecting to WiFi"));

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 40) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.print(F("Connected. IP: "));
    Serial.println(WiFi.localIP());
    showSplash("WiFi OK", "Ready to play!", "");
  } else {
    Serial.println(F("\nWiFi FAILED!"));
    showError("WiFi failed!");
    return;
  }

  delay(1000);

  showHelp();
  Serial.println(F("Ready. Send 'search' command via Serial."));
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("Ready to play!");
  display.println("Send command via");
  display.println("Serial Monitor");
  display.display();
}

void checkButtons() {
  if (millis() - lastBtnPress < 300) return; // Debounce 300ms

  if (digitalRead(BTN_PREV) == LOW) {
    Serial.println("BTN:PREV");
    lastBtnPress = millis();
  } else if (digitalRead(BTN_PLAY) == LOW) {
    Serial.println("BTN:PLAY");
    lastBtnPress = millis();
  } else if (digitalRead(BTN_NEXT) == LOW) {
    Serial.println("BTN:NEXT");
    lastBtnPress = millis();
  }
}

void loop() {
  processSerial();
  checkButtons();
  renderDisplay();
  delay(10);
}
