/*
  RFID Batch Cloner for Arduino Mega with RC522 Module

  Hardware Setup (SPI):
  - RST  -> Pin 8
  - SDA  -> Pin 10
  - MOSI -> Pin 51
  - MISO -> Pin 50
  - SCK  -> Pin 52
  - GND  -> GND
  - 3.3V -> 3.3V

  Required Library: MFRC522
  Install via: Tools -> Manage Libraries -> Search "MFRC522"

  Workflow:
  1. Read master badge first
  2. Clone master data to all subsequent badges
*/

#include <SPI.h>
#include <MFRC522.h>

// Pin definitions
#define RST_PIN 8
#define SS_PIN 10
#define LED_PIN LED_BUILTIN

// Create MFRC522 instance
MFRC522 mfrc522(SS_PIN, RST_PIN);

// RFID tag data storage
byte masterUID[10];  // UID can be 4, 7, or 10 bytes
byte masterUIDSize = 0;
byte masterSAK = 0;  // Select Acknowledge
MFRC522::PICC_Type masterType;

// Store master card data pages (for NTAG215: pages 4-129)
#define MAX_DATA_PAGES 130
byte masterDataPages[MAX_DATA_PAGES][4];
byte masterDataPagesCount = 0;

bool masterTagRead = false;
int cloneCount = 0;

// Custom UID mode
byte customUID[4];
bool customUIDMode = false;

enum State {
  MENU_SELECT,
  CUSTOM_UID_INPUT,
  CUSTOM_UID_CLONING,
  WAITING_MASTER,
  MASTER_ACQUIRED,
  CLONING
};

State currentState = MENU_SELECT;

void setup() {
  Serial.begin(9600);
  while (!Serial);  // Wait for serial port to connect

  SPI.begin();
  mfrc522.PCD_Init();
  mfrc522.PCD_DumpVersionToSerial();

  pinMode(LED_PIN, OUTPUT);

  Serial.println(F("========================================"));
  Serial.println(F("  RFID Batch Cloner v1.0"));
  Serial.println(F("  Arduino Mega + RC522"));
  Serial.println(F("========================================"));
  Serial.println();

  showMenu();
}

void loop() {
  switch (currentState) {
    case MENU_SELECT:
      // Wait for user to choose mode
      if (Serial.available()) {
        char choice = Serial.read();
        // Clear any remaining input
        while (Serial.available()) Serial.read();

        if (choice == '1' || choice == 'c' || choice == 'C') {
          Serial.println(F("\n--- CLONE MODE SELECTED ---"));
          customUIDMode = false;
          currentState = WAITING_MASTER;
          promptForMasterBadge();
        } else if (choice == '2' || choice == 'u' || choice == 'U') {
          Serial.println(F("\n--- CUSTOM UID MODE SELECTED ---"));
          customUIDMode = true;
          currentState = CUSTOM_UID_INPUT;
          promptForCustomUID();
        } else {
          Serial.println(F("\nInvalid choice. Please enter 1 or 2."));
          showMenu();
        }
      }
      break;

    case CUSTOM_UID_INPUT:
      // Wait for user to enter UID
      if (Serial.available()) {
        String input = Serial.readStringUntil('\n');
        input.trim();

        if (parseHexUID(input)) {
          Serial.println(F("\n[SUCCESS] Custom UID configured!"));
          Serial.print(F("UID: "));
          for (byte i = 0; i < 4; i++) {
            if (customUID[i] < 0x10) Serial.print("0");
            Serial.print(customUID[i], HEX);
            if (i < 3) Serial.print(" ");
          }
          Serial.println();
          Serial.println(F("\n--- ENTERING CUSTOM UID WRITE MODE ---"));
          Serial.println(F("Present MIFARE 1KB cards to write..."));
          Serial.println();
          currentState = CUSTOM_UID_CLONING;
          blinkLED(3, 200);
          delay(1000);
        } else {
          Serial.println(F("[ERROR] Invalid UID format. Try again."));
          promptForCustomUID();
        }
      }
      break;

    case CUSTOM_UID_CLONING:
      // Write custom UID to cards
      if (mfrc522.PICC_IsNewCardPresent() && mfrc522.PICC_ReadCardSerial()) {
        Serial.println(F("\n--- New card detected ---"));

        MFRC522::PICC_Type piccType = mfrc522.PICC_GetType(mfrc522.uid.sak);
        Serial.print(F("Card type: "));
        Serial.println(mfrc522.PICC_GetTypeName(piccType));
        Serial.print(F("SAK: 0x"));
        if (mfrc522.uid.sak < 0x10) Serial.print("0");
        Serial.println(mfrc522.uid.sak, HEX);

        // Check if it's a MIFARE 1KB (SAK 0x08)
        if (mfrc522.uid.sak == 0x08) {
          Serial.print(F("Writing custom UID... "));

          if (writeCustomUID()) {
            cloneCount++;
            Serial.println(F("[OK]"));
            Serial.print(F("Total written: "));
            Serial.println(cloneCount);
            blinkLED(2, 100);
          } else {
            Serial.println(F("[FAILED]"));
            Serial.println(F("Write error. Remove card and try again."));
            blinkLED(5, 100);
          }
        } else {
          Serial.println(F("[WARNING] Not a MIFARE 1KB (SAK should be 0x08)!"));
          Serial.println(F("Skipping this card."));
          blinkLED(4, 100);
        }

        mfrc522.PICC_HaltA();
        mfrc522.PCD_StopCrypto1();
        delay(1500);
      }

      // Check for user commands
      if (Serial.available()) {
        char cmd = Serial.read();
        if (cmd == 'r' || cmd == 'R') {
          resetToMenu();
        } else if (cmd == 's' || cmd == 'S') {
          showCustomUIDStatistics();
        }
      }
      break;

    case WAITING_MASTER:
      // Look for new cards
      if (mfrc522.PICC_IsNewCardPresent() && mfrc522.PICC_ReadCardSerial()) {
        if (readMasterBadge()) {
          currentState = MASTER_ACQUIRED;
          Serial.println(F("\n[SUCCESS] Master badge acquired!"));
          Serial.println(F("\n--- ENTERING CLONE MODE ---"));
          Serial.println(F("Present badges to clone..."));
          Serial.println();
          blinkLED(3, 200);
          delay(2000);  // Give time to remove master badge
        } else {
          Serial.println(F("[ERROR] Failed to read master badge. Try again."));
          blinkLED(5, 100);
          promptForMasterBadge();
        }
        mfrc522.PICC_HaltA();
        mfrc522.PCD_StopCrypto1();
      }
      break;

    case MASTER_ACQUIRED:
      currentState = CLONING;
      digitalWrite(LED_PIN, LOW);
      break;

    case CLONING:
      // Look for new cards to clone to
      if (mfrc522.PICC_IsNewCardPresent() && mfrc522.PICC_ReadCardSerial()) {
        Serial.println(F("\n--- New badge detected ---"));

        // Check if it's a writable card
        MFRC522::PICC_Type piccType = mfrc522.PICC_GetType(mfrc522.uid.sak);
        Serial.print(F("Card type: "));
        Serial.println(mfrc522.PICC_GetTypeName(piccType));

        // Check if card type matches master (for safety)
        if (piccType == masterType) {
          Serial.print(F("Cloning... "));

          if (writeTagData()) {
            cloneCount++;
            Serial.println(F("[OK]"));
            Serial.print(F("Total cloned: "));
            Serial.println(cloneCount);
            blinkLED(2, 100);
          } else {
            Serial.println(F("[FAILED]"));
            Serial.println(F("Write error. Remove badge and try again."));
            blinkLED(5, 100);
          }
        } else {
          Serial.println(F("[WARNING] Card type mismatch!"));
          Serial.print(F("Master is: "));
          Serial.println(mfrc522.PICC_GetTypeName(masterType));
          Serial.println(F("Skipping this card."));
          blinkLED(4, 100);
        }

        // Halt card and stop encryption
        mfrc522.PICC_HaltA();
        mfrc522.PCD_StopCrypto1();

        delay(1500);  // Debounce
      }

      // Check for user commands
      if (Serial.available()) {
        char cmd = Serial.read();
        if (cmd == 'r' || cmd == 'R') {
          resetToMaster();
        } else if (cmd == 's' || cmd == 'S') {
          showStatistics();
        }
      }
      break;
  }
}

void promptForMasterBadge() {
  Serial.println(F(">>> STEP 1: Present MASTER badge to read <<<"));
  Serial.println(F("(This badge will be the template for cloning)"));
  Serial.println();
  digitalWrite(LED_PIN, HIGH);
}

bool readMasterBadge() {
  // Store the UID
  masterUIDSize = mfrc522.uid.size;
  for (byte i = 0; i < masterUIDSize; i++) {
    masterUID[i] = mfrc522.uid.uidByte[i];
  }

  // Store SAK and card type
  masterSAK = mfrc522.uid.sak;
  masterType = mfrc522.PICC_GetType(masterSAK);

  Serial.println(F("\nMaster Badge Information:"));
  printTagData();

  // Read all data pages from master card
  Serial.println(F("\nReading data pages from master card..."));

  if (masterType == MFRC522::PICC_TYPE_MIFARE_UL) {
    // For NTAG215: read pages 4-129 (user data)
    // MIFARE Read returns 4 pages at a time (16 bytes)
    masterDataPagesCount = 4;  // Start at 4 (first data page)
    int readErrors = 0;

    // Read in blocks of 4 pages
    for (byte startPage = 4; startPage < 130; startPage += 4) {
      byte buffer[18];
      byte size = sizeof(buffer);
      MFRC522::StatusCode status = mfrc522.MIFARE_Read(startPage, buffer, &size);

      if (status == MFRC522::STATUS_OK) {
        // MIFARE_Read returns 16 bytes (4 pages of 4 bytes each)
        for (byte i = 0; i < 16 && (startPage + i/4) < 130; i += 4) {
          byte pageNum = startPage + (i / 4);
          masterDataPages[pageNum][0] = buffer[i];
          masterDataPages[pageNum][1] = buffer[i + 1];
          masterDataPages[pageNum][2] = buffer[i + 2];
          masterDataPages[pageNum][3] = buffer[i + 3];
          masterDataPagesCount = pageNum + 1;
        }

        // Progress indicator
        if (startPage % 20 == 0) Serial.print(F("."));

      } else {
        readErrors++;
        // NTAG215 has 540 bytes = 135 pages, but some are reserved
        // Stop if we get errors (reached end of user memory)
        if (readErrors > 2) {
          break;
        }
      }

      delay(10);
    }

    Serial.println();
    Serial.print(F("Successfully read "));
    Serial.print(masterDataPagesCount - 4);
    Serial.print(F(" data pages (pages 4-"));
    Serial.print(masterDataPagesCount - 1);
    Serial.println(F(")"));

    if (masterDataPagesCount <= 4) {
      Serial.println(F("WARNING: No data pages were read!"));
      Serial.println(F("Master card might be empty or read failed."));
    }
  } else {
    Serial.println(F("Non-Ultralight cards not fully supported for data cloning."));
  }

  masterTagRead = true;
  return true;
}

bool writeTagData() {
  // This function tries to clone both UID and data
  // If UID write fails (locked), it continues with data only

  MFRC522::StatusCode status;
  byte buffer[16];
  bool uidWriteSuccess = false;
  bool dataWriteSuccess = false;

  Serial.println(F("\n=== CLONING OPERATION ==="));

  // Handle based on card type
  if (masterType == MFRC522::PICC_TYPE_MIFARE_UL) {
    // MIFARE Ultralight - uses pages (4 bytes each)
    // UID is in pages 0 and 1

    if (masterUIDSize == 7) {
      // Show what we're trying to write
      Serial.println(F("\n--- Clone Operation Details ---"));
      Serial.print(F("Master UID to clone: "));
      for (byte i = 0; i < 7; i++) {
        if (masterUID[i] < 0x10) Serial.print("0");
        Serial.print(masterUID[i], HEX);
        Serial.print(" ");
      }
      Serial.println();

      // Read current UID from target card
      Serial.print(F("Target card current UID: "));
      for (byte i = 0; i < mfrc522.uid.size; i++) {
        if (mfrc522.uid.uidByte[i] < 0x10) Serial.print("0");
        Serial.print(mfrc522.uid.uidByte[i], HEX);
        Serial.print(" ");
      }
      Serial.println();

      // Test write to data page first (to prove card is writable)
      Serial.println(F("\nTest: Writing to data page 5 (should work)..."));
      byte testData[4] = {0x54, 0x45, 0x53, 0x54};  // "TEST"
      status = mfrc522.MIFARE_Ultralight_Write(5, testData, 4);
      Serial.print(F("Data page write result: "));
      Serial.println(mfrc522.GetStatusCodeName(status));
      if (status == MFRC522::STATUS_OK) {
        Serial.println(F("✓ Card IS writable (data pages work)"));
      } else {
        Serial.println(F("✗ Card write failed - hardware issue?"));
      }

      Serial.println(F("\nNow attempting to write to UID pages (0-2)..."));
      Serial.println(F("(This is what's locked on regular NTAG215)"));

      // Page 0: UID0, UID1, UID2, BCC0
      byte page0[4];
      page0[0] = masterUID[0];
      page0[1] = masterUID[1];
      page0[2] = masterUID[2];
      page0[3] = 0x88 ^ masterUID[0] ^ masterUID[1] ^ masterUID[2];  // BCC0

      // Page 1: UID3, UID4, UID5, UID6
      byte page1[4];
      page1[0] = masterUID[3];
      page1[1] = masterUID[4];
      page1[2] = masterUID[5];
      page1[3] = masterUID[6];

      Serial.print(F("Writing page 0: "));
      for (byte i = 0; i < 4; i++) {
        if (page0[i] < 0x10) Serial.print("0");
        Serial.print(page0[i], HEX);
        Serial.print(" ");
      }
      Serial.println();

      // Try Gen1 direct write first
      status = mfrc522.MIFARE_Ultralight_Write(0, page0, 4);
      Serial.print(F("Result: "));
      Serial.println(mfrc522.GetStatusCodeName(status));

      if (status != MFRC522::STATUS_OK) {
        // Gen1 failed, try Gen2 magic card unlock sequence
        Serial.println(F("\nTrying Gen2 magic card unlock..."));

        // Send magic wakeup command for Gen2 cards
        byte unlockCmd1[] = {0x40};
        byte unlockCmd2[] = {0x43};

        // Try first unlock method
        status = mfrc522.PCD_TransceiveData(unlockCmd1, 1, buffer, &buffer[0], NULL, 0, false);
        if (status == MFRC522::STATUS_OK) {
          // Try write again after unlock
          status = mfrc522.MIFARE_Ultralight_Write(0, page0, 4);
        }

        if (status != MFRC522::STATUS_OK) {
          Serial.print(F("\n✗ Page 0 write FAILED: "));
          Serial.println(mfrc522.GetStatusCodeName(status));
          Serial.println(F("✗ UID is LOCKED on this card"));
          uidWriteSuccess = false;
        } else {
          uidWriteSuccess = true;
        }
      } else {
        uidWriteSuccess = true;
      }

      // Try to write page 1 (only if page 0 succeeded)
      if (uidWriteSuccess) {
        Serial.print(F("Writing page 1: "));
        for (byte i = 0; i < 4; i++) {
          if (page1[i] < 0x10) Serial.print("0");
          Serial.print(page1[i], HEX);
          Serial.print(" ");
        }
        Serial.println();

        status = mfrc522.MIFARE_Ultralight_Write(1, page1, 4);
        Serial.print(F("Result: "));
        Serial.println(mfrc522.GetStatusCodeName(status));

        if (status != MFRC522::STATUS_OK) {
          Serial.println(F("\n✗ Page 1 write failed"));
          uidWriteSuccess = false;
        } else {
          Serial.println(F("✓ UID write successful!"));
        }
      }

      // Re-initialize card communication after UID write attempts
      // Failed UID writes can disrupt communication
      if (!uidWriteSuccess) {
        Serial.println(F("\nRe-establishing card communication..."));
        mfrc522.PICC_HaltA();
        mfrc522.PCD_StopCrypto1();
        delay(100);

        // Try to re-select the card
        if (!mfrc522.PICC_IsNewCardPresent() || !mfrc522.PICC_ReadCardSerial()) {
          Serial.println(F("ERROR: Lost communication with card!"));
          Serial.println(F("Remove card, then place it back and try again."));
          return false;
        }
        Serial.println(F("✓ Card communication restored"));
      }

      // Now write data pages regardless of UID success
      Serial.println(F("\n--- Writing Data Pages ---"));
      Serial.print(F("Copying pages 4-"));
      Serial.print(masterDataPagesCount - 1);
      Serial.print(F(" ("));
      Serial.print(masterDataPagesCount - 4);
      Serial.println(F(" pages)"));

      int successCount = 0;
      int failCount = 0;

      if (masterDataPagesCount <= 4) {
        Serial.println(F("No data pages to write (master had no data)."));
      } else {
        for (byte page = 4; page < masterDataPagesCount && page < 130; page++) {
          status = mfrc522.MIFARE_Ultralight_Write(page, masterDataPages[page], 4);

          if (status == MFRC522::STATUS_OK) {
            successCount++;
          } else {
            failCount++;
            // Don't spam errors, just count them
            if (failCount == 1) {
              Serial.print(F("First data write error at page "));
              Serial.print(page);
              Serial.print(F(": "));
              Serial.println(mfrc522.GetStatusCodeName(status));
            }
          }

          // Progress indicator every 10 pages
          if (page % 10 == 0) {
            Serial.print(F("."));
          }

          delay(10);  // Small delay between writes
        }
      }

      Serial.println();
      int totalDataPages = (masterDataPagesCount > 4) ? (masterDataPagesCount - 4) : 0;
      Serial.print(F("Data pages written: "));
      Serial.print(successCount);
      Serial.print(F(" / "));
      Serial.print(totalDataPages);
      Serial.println();

      if (totalDataPages == 0) {
        Serial.println(F("WARNING: No data to clone (master had no data pages)"));
      }

      dataWriteSuccess = (successCount > 0);

      // Summary
      Serial.println(F("\n=== CLONE SUMMARY ==="));
      if (uidWriteSuccess) {
        Serial.println(F("✓ UID: Cloned successfully"));
      } else {
        Serial.println(F("✗ UID: FAILED (card has locked UID)"));
        Serial.println(F("  WARNING: Card will NOT work for access control!"));
        Serial.println(F("  Access readers check UID, not data."));
      }

      if (dataWriteSuccess) {
        Serial.print(F("✓ Data: "));
        Serial.print(successCount);
        Serial.println(F(" pages copied"));
      } else {
        Serial.println(F("✗ Data: No pages written"));
      }

      // Return true if either UID or data succeeded
      return (uidWriteSuccess || dataWriteSuccess);

    } else if (masterUIDSize == 4) {
      // 4-byte UID for Ultralight
      byte page0[4];
      page0[0] = masterUID[0];
      page0[1] = masterUID[1];
      page0[2] = masterUID[2];
      page0[3] = masterUID[0] ^ masterUID[1] ^ masterUID[2] ^ masterUID[3];  // BCC

      status = mfrc522.MIFARE_Ultralight_Write(0, page0, 4);

      if (status == MFRC522::STATUS_OK) {
        uidWriteSuccess = true;
        Serial.println(F("✓ UID write successful!"));
      } else {
        Serial.print(F("\n✗ UID write failed: "));
        Serial.println(mfrc522.GetStatusCodeName(status));
        uidWriteSuccess = false;
      }

      // Write data pages
      Serial.println(F("\n--- Writing Data Pages ---"));
      int successCount = 0;

      for (byte page = 4; page < masterDataPagesCount && page < 130; page++) {
        status = mfrc522.MIFARE_Ultralight_Write(page, masterDataPages[page], 4);
        if (status == MFRC522::STATUS_OK) successCount++;
        if (page % 10 == 0) Serial.print(F("."));
        delay(10);
      }

      Serial.println();
      dataWriteSuccess = (successCount > 0);

      // Summary
      Serial.println(F("\n=== CLONE SUMMARY ==="));
      if (uidWriteSuccess) {
        Serial.println(F("✓ UID: Cloned successfully"));
      } else {
        Serial.println(F("✗ UID: FAILED (locked)"));
      }
      if (dataWriteSuccess) {
        Serial.print(F("✓ Data: "));
        Serial.print(successCount);
        Serial.println(F(" pages copied"));
      }

      return (uidWriteSuccess || dataWriteSuccess);
    }

  } else {
    // MIFARE Classic - uses blocks (16 bytes each)

    if (masterUIDSize == 4) {
      // 4-byte UID for Classic
      for (byte i = 0; i < 4; i++) {
        buffer[i] = masterUID[i];
      }

      // Calculate BCC (Block Check Character) - XOR of UID bytes
      buffer[4] = buffer[0] ^ buffer[1] ^ buffer[2] ^ buffer[3];

      // Attempt direct write to block 0 (works on Gen1a magic cards)
      status = mfrc522.MIFARE_Write(0, buffer, 16);

      if (status == MFRC522::STATUS_OK) {
        return true;
      } else {
        Serial.print(F("\nWrite failed: "));
        Serial.println(mfrc522.GetStatusCodeName(status));
        Serial.println(F("Note: Most cards have locked UIDs."));
        Serial.println(F("You need special 'magic' cards with writable UID."));
        return false;
      }

    } else if (masterUIDSize == 7) {
      // 7-byte UID for Classic
      for (byte i = 0; i < 7; i++) {
        buffer[i] = masterUID[i];
      }

      // Calculate BCC values
      buffer[7] = buffer[0] ^ buffer[1] ^ buffer[2] ^ 0x88;  // BCC1
      buffer[8] = buffer[3] ^ buffer[4] ^ buffer[5] ^ buffer[6];  // BCC2

      status = mfrc522.MIFARE_Write(0, buffer, 16);

      if (status == MFRC522::STATUS_OK) {
        return true;
      } else {
        Serial.print(F("\nWrite failed: "));
        Serial.println(mfrc522.GetStatusCodeName(status));
        Serial.println(F("Note: Most cards have locked UIDs."));
        Serial.println(F("You need special 'magic' cards with writable UID."));
        return false;
      }
    }
  }

  Serial.print(F("\nUnsupported UID size: "));
  Serial.print(masterUIDSize);
  Serial.println(F(" bytes"));
  return false;
}

void printTagData() {
  Serial.print(F("  Card type: "));
  Serial.println(mfrc522.PICC_GetTypeName(masterType));

  // Try to detect NTAG215 specifically
  if (masterType == MFRC522::PICC_TYPE_MIFARE_UL) {
    // Read page 3 to check version
    byte buffer[18];
    byte size = sizeof(buffer);
    MFRC522::StatusCode status = mfrc522.MIFARE_Read(3, buffer, &size);
    if (status == MFRC522::STATUS_OK) {
      // NTAG215 has specific capability container
      if (buffer[2] == 0x12) {  // NTAG215 identifier
        Serial.println(F("  Detected: NTAG215"));
      }
    }
  }

  Serial.print(F("  UID: "));
  for (byte i = 0; i < masterUIDSize; i++) {
    if (masterUID[i] < 0x10) Serial.print("0");
    Serial.print(masterUID[i], HEX);
    if (i < masterUIDSize - 1) Serial.print(" ");
  }
  Serial.println();

  Serial.print(F("  UID Size: "));
  Serial.print(masterUIDSize);
  Serial.println(F(" bytes"));

  Serial.print(F("  SAK: 0x"));
  if (masterSAK < 0x10) Serial.print("0");
  Serial.println(masterSAK, HEX);
}

void blinkLED(int times, int delayMs) {
  for (int i = 0; i < times; i++) {
    digitalWrite(LED_PIN, HIGH);
    delay(delayMs);
    digitalWrite(LED_PIN, LOW);
    delay(delayMs);
  }
}

void resetToMaster() {
  Serial.println(F("\n========================================"));
  Serial.println(F("RESETTING - Reading new master badge..."));
  Serial.println(F("========================================\n"));

  masterTagRead = false;
  cloneCount = 0;
  currentState = WAITING_MASTER;

  promptForMasterBadge();
}

void showStatistics() {
  Serial.println(F("\n========================================"));
  Serial.println(F("STATISTICS"));
  Serial.println(F("========================================"));
  Serial.print(F("Master badge acquired: "));
  Serial.println(masterTagRead ? F("YES") : F("NO"));

  if (masterTagRead) {
    Serial.println(F("\nMaster Badge Information:"));
    printTagData();
  }

  Serial.print(F("\nTotal badges cloned: "));
  Serial.println(cloneCount);
  Serial.println(F("========================================"));
  Serial.println(F("\nCommands:"));
  Serial.println(F("  R - Reset and read new master"));
  Serial.println(F("  S - Show statistics"));
  Serial.println();
}

void showMenu() {
  Serial.println(F("========================================"));
  Serial.println(F("SELECT MODE:"));
  Serial.println(F("========================================"));
  Serial.println(F("1. Clone Mode - Read and clone a tag"));
  Serial.println(F("2. Custom UID - Type a custom UID"));
  Serial.println(F("========================================"));
  Serial.println(F("Enter your choice (1 or 2):"));
}

void promptForCustomUID() {
  Serial.println(F("\n>>> Enter 4-byte UID in hexadecimal <<<"));
  Serial.println(F("Format: XX XX XX XX (e.g., 5A 50 4D 82)"));
  Serial.println(F("You can use spaces or no spaces"));
  Serial.println();
}

bool parseHexUID(String input) {
  // Remove all spaces and convert to uppercase
  input.replace(" ", "");
  input.toUpperCase();

  // Check length (should be 8 hex characters for 4 bytes)
  if (input.length() != 8) {
    Serial.println(F("ERROR: UID must be exactly 4 bytes (8 hex characters)"));
    return false;
  }

  // Parse each byte
  for (byte i = 0; i < 4; i++) {
    String byteStr = input.substring(i * 2, i * 2 + 2);

    // Check if valid hex
    for (byte j = 0; j < byteStr.length(); j++) {
      char c = byteStr.charAt(j);
      if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) {
        Serial.print(F("ERROR: Invalid hex character '"));
        Serial.print(c);
        Serial.println(F("'"));
        return false;
      }
    }

    // Convert to byte
    customUID[i] = (byte)strtol(byteStr.c_str(), NULL, 16);
  }

  return true;
}

bool writeCustomUID() {
  // Write 4-byte UID to MIFARE Classic 1K (SAK 0x08)
  MFRC522::StatusCode status;
  byte buffer[16];

  Serial.println(F("\n=== CUSTOM UID WRITE ==="));
  Serial.print(F("Target UID: "));
  for (byte i = 0; i < 4; i++) {
    if (customUID[i] < 0x10) Serial.print("0");
    Serial.print(customUID[i], HEX);
    Serial.print(" ");
  }
  Serial.println();

  // Prepare block 0 with UID
  for (byte i = 0; i < 4; i++) {
    buffer[i] = customUID[i];
  }

  // Calculate BCC (Block Check Character) - XOR of UID bytes
  buffer[4] = buffer[0] ^ buffer[1] ^ buffer[2] ^ buffer[3];

  // Fill rest of block 0 with default values
  buffer[5] = 0x00;   // Internal byte
  buffer[6] = 0x00;   // Internal byte
  buffer[7] = 0x00;   // Internal byte
  buffer[8] = 0x00;   // Internal byte
  buffer[9] = 0x00;   // Internal byte
  buffer[10] = 0x00;  // Internal byte
  buffer[11] = 0x00;  // Internal byte
  buffer[12] = 0x00;  // Internal byte
  buffer[13] = 0x00;  // Internal byte
  buffer[14] = 0x00;  // Internal byte
  buffer[15] = 0x00;  // Internal byte

  Serial.println(F("Attempting to write block 0..."));
  Serial.print(F("Block 0 data: "));
  for (byte i = 0; i < 16; i++) {
    if (buffer[i] < 0x10) Serial.print("0");
    Serial.print(buffer[i], HEX);
    Serial.print(" ");
  }
  Serial.println();

  // Try Gen1 direct write first
  status = mfrc522.MIFARE_Write(0, buffer, 16);
  Serial.print(F("Write result: "));
  Serial.println(mfrc522.GetStatusCodeName(status));

  if (status == MFRC522::STATUS_OK) {
    Serial.println(F("✓ UID write successful!"));
    return true;
  } else {
    Serial.println(F("✗ UID write FAILED"));
    Serial.println(F("Note: This requires a magic card with writable UID (Gen1/Gen2)"));
    return false;
  }
}

void resetToMenu() {
  Serial.println(F("\n========================================"));
  Serial.println(F("RESETTING - Returning to main menu..."));
  Serial.println(F("========================================\n"));

  masterTagRead = false;
  customUIDMode = false;
  cloneCount = 0;
  currentState = MENU_SELECT;

  showMenu();
}

void showCustomUIDStatistics() {
  Serial.println(F("\n========================================"));
  Serial.println(F("CUSTOM UID MODE STATISTICS"));
  Serial.println(F("========================================"));
  Serial.print(F("Custom UID: "));
  for (byte i = 0; i < 4; i++) {
    if (customUID[i] < 0x10) Serial.print("0");
    Serial.print(customUID[i], HEX);
    if (i < 3) Serial.print(" ");
  }
  Serial.println();
  Serial.print(F("\nTotal cards written: "));
  Serial.println(cloneCount);
  Serial.println(F("========================================"));
  Serial.println(F("\nCommands:"));
  Serial.println(F("  R - Return to main menu"));
  Serial.println(F("  S - Show statistics"));
  Serial.println();
}
