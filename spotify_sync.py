import time
import subprocess
import serial
import serial.tools.list_ports
import sys

# Konfigurasi baud rate sesuai dengan ESP32
BAUD_RATE = 115200

def get_esp32_port():
    """Otomatis mencari port Serial yang digunakan oleh ESP32."""
    ports = serial.tools.list_ports.comports()
    for port in ports:
        # ESP32-C3 Super Mini biasanya terdeteksi sebagai USB Serial Device atau CH340 / CP210x / CDC
        if "USB" in port.description or "Serial" in port.description or "UART" in port.description:
            return port.device
    
    # Jika tidak ketemu spesifik, kembalikan port USB pertama yang ada
    for port in ports:
        if "/dev/ttyUSB" in port.device or "/dev/ttyACM" in port.device:
            return port.device
    return None

def get_spotify_track():
    """Mengambil judul lagu dan artis yang sedang diputar di Spotify lewat playerctl."""
    try:
        # Menjalankan perintah playerctl untuk mendapatkan "Track - Artist"
        result = subprocess.run(
            ["playerctl", "-p", "spotify", "metadata", "--format", "{{title}} {{artist}}"],
            capture_output=True, text=True, check=True
        )
        return result.stdout.strip()
    except Exception:
        return ""

def get_spotify_position():
    try:
        result = subprocess.run(
            ["playerctl", "-p", "spotify", "position"],
            capture_output=True, text=True, check=True
        )
        return float(result.stdout.strip())
    except Exception:
        return 0.0

def get_spotify_status():
    try:
        result = subprocess.run(
            ["playerctl", "-p", "spotify", "status"],
            capture_output=True, text=True, check=True
        )
        return result.stdout.strip().lower()
    except Exception:
        return "stopped"

def main():
    print("Mencari port ESP32...")
    port = get_esp32_port()
    
    if not port:
        print("❌ ESP32 tidak ditemukan! Pastikan sudah dicolok ke USB.")
        port = input("Masukkan port manual (misal: /dev/ttyACM0): ").strip()
        if not port:
            sys.exit(1)
            
    print(f"✅ ESP32 terdeteksi di: {port}")
    
    try:
        ser = serial.Serial(port, BAUD_RATE, timeout=1)
        time.sleep(2) # Tunggu koneksi stabil
        print("✅ Terhubung ke ESP32! Menunggu lagu dari Spotify...\n")
    except Exception as e:
        print(f"❌ Gagal membuka port {port}: {e}")
        print("Coba jalankan perintah ini jika permission denied: sudo chmod a+rw " + port)
        sys.exit(1)

    last_track = ""
    last_status = ""
    last_check_time = 0

    try:
        while True:
            # 1. Baca perintah tombol dari ESP32 (jika ada)
            if ser.in_waiting > 0:
                line = ser.readline().decode('utf-8', errors='ignore').strip()
                if line == "BTN:PREV":
                    print("⏪ Tombol Ditekan: Previous")
                    # Spotify default behavior: if pos > 3s, 'previous' restarts song.
                    # To force previous song, we check position and double-click if necessary.
                    pos = get_spotify_position()
                    subprocess.run(["playerctl", "-p", "spotify", "previous"])
                    if pos > 3.0:
                        time.sleep(0.1)
                        subprocess.run(["playerctl", "-p", "spotify", "previous"])
                elif line == "BTN:PLAY":
                    print("⏯️ Tombol Ditekan: Play/Pause")
                    subprocess.run(["playerctl", "-p", "spotify", "play-pause"])
                elif line == "BTN:NEXT":
                    print("⏭️ Tombol Ditekan: Next")
                    subprocess.run(["playerctl", "-p", "spotify", "next"])

            # 2. Update status Spotify tiap 1 detik
            now = time.time()
            if now - last_check_time >= 1.0:
                last_check_time = now
                current_track = get_spotify_track()
                current_status = get_spotify_status()
                
                if current_track and current_track != last_track:
                    print(f"🎵 Lagu baru terdeteksi: {current_track}")
                    pos = get_spotify_position()
                    
                    command = f"search {current_track}|{pos}\n"
                    ser.write(command.encode('utf-8'))
                    
                    last_track = current_track
                    last_status = current_status
                    
                elif current_status != last_status:
                    if current_status == "playing":
                        pos = get_spotify_position()
                        print(f"▶️ Resumed at {pos}s")
                        command = f"resume {pos}\n"
                        ser.write(command.encode('utf-8'))
                        ser.flush()
                    else:
                        print(f"⏸️ Paused (Status: {current_status})")
                        command = "pause\n"
                        ser.write(command.encode('utf-8'))
                        ser.flush()
                    last_status = current_status
                    
            time.sleep(0.05) # Loop cepat agar tombol responsif
            
    except KeyboardInterrupt:
        print("\nDihentikan oleh pengguna.")
    finally:
        if 'ser' in locals() and ser.is_open:
            ser.close()

if __name__ == "__main__":
    main()
