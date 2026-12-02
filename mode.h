#pragma once
#include <Arduino.h>

// Operating mode, persisted in NVS (namespace "radio", key "mode").
//
//   MODE_RADIO     : Wi-Fi + web UI + Internet radio streaming (default)
//   MODE_BLUETOOTH : Bluetooth A2DP speaker. Wi-Fi is NOT started (this board
//                    has no PSRAM, so Wi-Fi and Bluetooth Classic cannot run
//                    together with audio).
//
// Switching mode always goes through a reboot: the new mode is saved, then
// ESP.restart(). setup() reads it back and brings up only what that mode needs.
enum RunMode : uint8_t {
  MODE_RADIO     = 0,
  MODE_BLUETOOTH = 1,
};

RunMode     mode_load();                 // read from NVS (call once in setup)
RunMode     mode_get();                  // current mode (after mode_load)
void        mode_save(RunMode m);        // persist only, no reboot
void        mode_switchTo(RunMode m);    // persist + ESP.restart() (never returns)
const char* mode_name(RunMode m);
