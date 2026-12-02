#pragma once
#include <Arduino.h>

// allowCanvas=false: skip the 134 KB off-screen framebuffer and draw straight
// to the panel (used in Bluetooth mode, where the BT stack needs that RAM).
void   display_begin(bool allowCanvas = true);
void   display_loop();                 // periodic redraws (scrolling title etc.)

// Splash screen helpers (shown during setup, replaced once playback starts)
void   display_showBoot(const char* hostname);
void   display_showIP(const char* ip);

void   display_setStation(const String& name, int index, int total);
void   display_setStreamTitle(const String& title);
void   display_setVolume(uint8_t v, uint8_t maxV, bool muted);
void   display_setStatus(const String& s);     // "Connexion...", "En cours", etc.
void   display_setWifi(bool connected, const String& ssidOrIp);

void   display_setBacklight(uint8_t pct);     // 0..100
uint8_t display_getBacklight();

void   display_forceRedraw();

// ---- Bluetooth mode ---------------------------------------------------------
// Switches the main screen to the Bluetooth layout (header, waiting / track
// card, transport icons driven by the phone's playback state).
void   display_setBluetoothMode(const String& deviceName);
void   display_setBtState(bool connected, bool playing, const String& peerName);
void   display_setBtTrack(const String& title, const String& artist);
void   display_setBtOneTrack(bool on);   // "1 piste" indicator in the header
