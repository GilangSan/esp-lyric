# ESP32 Spotify Lyric Display & Remote Controller

A hardware and software project that transforms an ESP32 into a real-time synchronized Spotify lyric display and physical remote control. Designed specifically for Linux environments, this project uses a Python companion script to bridge your PC's Spotify client with the ESP32 over a USB Serial connection.

## Features

- **Real-Time Synchronized Lyrics**: Fetches time-synced lyrics from LRCLIB and perfectly aligns them with your Spotify playback, compensating for network latency and pause offsets.
- **Physical Media Controls**: Control your PC's Spotify playback (Previous, Play/Pause, Next) using physical push buttons wired directly to the ESP32.
- **Smart Word-Wrap OLED UI**: Displays lyrics elegantly on a 128x64 SSD1306 OLED screen with custom word-wrapping and centering algorithms to ensure words are never cut in half.
- **No Spotify API Tokens Required**: Uses `playerctl` via D-Bus on Linux to capture metadata, entirely bypassing the need for complex Spotify Developer OAuth setups.
- **Memory Optimized**: Employs streaming JSON filters to safely process massive payloads from the LRCLIB API without overflowing the ESP32's limited RAM.

## Hardware Requirements

- **ESP32-C3 Super Mini** (or any standard ESP32 board)
- **128x64 SSD1306 OLED Display** (I2C)
- **3x Push Buttons**
- Breadboard and jumper wires
- Micro-USB / Type-C cable for serial communication

### Wiring Guide

#### OLED Display (I2C)
- **VCC**: 3.3V or 5V (depending on your OLED module)
- **GND**: GND
- **SDA**: GPIO 8
- **SCL**: GPIO 9

#### Hardware Buttons
All buttons utilize internal pull-up resistors (`INPUT_PULLUP`). Wire one leg of each button to the respective GPIO, and the other leg to **GND**.
- **Previous Button**: GPIO 2
- **Play/Pause Button**: GPIO 3
- **Next Button**: GPIO 4

## Software Requirements

### PC / Host Machine (Linux)
- Python 3.x
- `playerctl` (A command-line utility and library for controlling media players that implement the MPRIS D-Bus Interface)
- `pyserial` library

Install dependencies on Debian/Ubuntu-based systems:
```bash
sudo apt update
sudo apt install playerctl python3-serial
```

### ESP32
- PlatformIO or Arduino IDE
- `ArduinoJson` (v6 or higher)
- `Adafruit GFX Library`
- `Adafruit SSD1306`

## Setup and Usage

### 1. Flash the ESP32
1. Open the project in PlatformIO.
2. Navigate to `src/main.cpp`.
3. Update the Wi-Fi credentials:
   ```cpp
   const char* WIFI_SSID = "YOUR_WIFI_SSID";
   const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";
   ```
4. Compile and upload the code to your ESP32.

### 2. Run the Companion Script
The ESP32 relies on the Python script to know what is currently playing and to relay hardware button presses back to the PC.

1. Ensure the Serial Monitor in your IDE is **closed** to free the serial port.
2. Start playing a track on Spotify on your Linux machine.
3. Run the companion script:
   ```bash
   python3 spotify_sync.py
   ```

The script will automatically auto-detect the ESP32's serial port, fetch the current playback state via `playerctl`, and send the data to the ESP32. The ESP32 will then connect to LRCLIB, download the synchronized lyrics, calculate the latency offset, and display the lyrics in perfect sync.

## How It Works

1. **Polling**: The Python script polls `playerctl` every 1 second to check for track or playback state changes.
2. **Synchronization**: When a change is detected, it sends a payload containing the track name, artist, and exact timestamp (e.g., `search Track Name Artist Name|1.53`) over Serial.
3. **Fetching**: The ESP32 queries the `lrclib.net` API. To prevent memory crashes from large arrays, it parses the HTTP stream manually to extract the ID, then fetches the minimal JSON data.
4. **Latency Compensation**: The ESP32 calculates the duration it took to download the lyrics and offsets the playback timer, ensuring the lyrics jump exactly to the correct line despite network latency.
5. **Control Loop**: The Python script loops rapidly (every 0.05s) checking the serial buffer. When a hardware button on the ESP32 is pressed, it prints a command (e.g., `BTN:NEXT`) which Python catches and proxies to `playerctl`.

## API Acknowledgement
Lyrics are provided by the [LRCLIB](https://lrclib.net/) API.
