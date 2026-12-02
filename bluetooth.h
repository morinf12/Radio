#pragma once
#include <Arduino.h>

// Bluetooth A2DP sink ("Bluetooth speaker" mode).
// Audio goes out through the same PCM5102 I2S DAC as the radio.
// AVRCP gives us track metadata and lets the buttons control the phone.
//
// Only call bt_begin() in MODE_BLUETOOTH, with Wi-Fi never started.

void    bt_begin(const char* deviceName);
void    bt_loop();                       // housekeeping (volume persistence)

bool    bt_isConnected();
bool    bt_isPlaying();
String  bt_peerName();                   // name of the connected phone, or ""
const String& bt_deviceName();           // our advertised name

// Returns true (and fills title/artist) when metadata changed since last call.
bool    bt_takeMetadata(String& title, String& artist);

void    bt_playPause();
void    bt_next();
void    bt_prev();
void    bt_disconnect();

uint8_t bt_getVolume();                  // 0..MAX_VOLUME (same scale as radio)
