// =============================================================================
//  ESP32 Internet Radio - fichier principal pour l'Arduino IDE
// =============================================================================
//  Le code est dans les fichiers .cpp/.h de ce dossier (setup() et loop() sont
//  dans radio.cpp). Ce fichier .ino existe seulement parce que l'Arduino IDE
//  exige un .ino portant le meme nom que le dossier. Ne pas y ajouter de code.
//
//  Reglages Arduino IDE (voir README.md, section "Compiler avec l'Arduino IDE"):
//    Carte .............. esp32 par Espressif, version 2.0.17 (PAS 3.x)
//                         -> "ESP32 Dev Module"
//    Partition Scheme ... "No OTA (2MB APP/2MB SPIFFS)" (la vraie table est
//                         partitions.csv, utilise automatiquement)
//    Flash Mode ......... DIO
//    Core Debug Level ... Warn
//
//  Bibliotheques:
//    - ArduinoJson (Benoit Blanchon) 7.x ............ Gestionnaire de bibliotheques
//    - Adafruit GFX Library ......................... Gestionnaire de bibliotheques
//    - Adafruit ST7735 and ST7789 Library ........... Gestionnaire de bibliotheques
//    - ESP32-audioI2S : deja inclus dans src/audioI2S (version allegee)
//    - ESP32-A2DP (pschatzmann) ..................... ZIP GitHub
// =============================================================================
