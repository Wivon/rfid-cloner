# RFID Batch Cloner (Arduino Mega + RC522)

Compact Arduino sketch to read one RFID/NFC badge and clone its UID + data pages onto compatible tags using an RC522 reader.

## Hardware
- Board: Arduino Mega 2560 (uses hardware SPI)
- Reader: RC522 wired RST→8, SDA→10, MOSI→51, MISO→50, SCK→52, 3.3V/GND
- Tags: NTAG215 / MIFARE Ultralight preferred; “magic” cards needed for writable UIDs

## Setup
1) Install MFRC522 library (Arduino IDE → Tools → Manage Libraries → search “MFRC522”).  
2) Open `main_ino/main_ino.ino`, select `Arduino Mega 2560`, correct COM/USB port.  
3) Upload the sketch; set Serial Monitor to 9600 baud.

## Use
1) Present the **master** badge when prompted (prints UID, type, data pages).  
2) After “ENTERING CLONE MODE”, tap target badges to copy data; UID cloning only works on writable UID cards.  
3) Serial commands: `R` reset/read new master, `S` show stats. LED blinks indicate success/fail.

## Notes
- Data page cloning targets pages 4–129 on NTAG215.  
- Use only on tags you’re authorized to duplicate; many access systems forbid cloning.
