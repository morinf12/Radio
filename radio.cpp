// =============================================================================
//  ESP32 Internet Radio - main entry point
//  Hardware: ESP32 (Wemos MiniKit) + ST7789V3 (240x280) + PCM5102 I2S DAC
//            + 4 push buttons (prev / next / play-pause / stop)
//
//  Two run modes (persisted in NVS, switching = save + reboot):
//    - Radio     : Wi-Fi, web UI, OTA, Internet radio streaming
//    - Bluetooth : A2DP speaker for a phone (no Wi-Fi: not enough RAM for both)
//  Long press STOP (2 s) toggles the mode. Holding STOP while powering up
//  forces Radio mode (rescue, e.g. to get the web UI / OTA back).
// =============================================================================
#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_log.h>
#include <esp_bt.h>

#include "config.h"
#include "display.h"
#include "audio_player.h"
#include "controls.h"
#include "stations.h"
#include "webui.h"
#include "mode.h"
#include "bluetooth.h"

static String loadHostname() {
  String hostname;
  Preferences p;
  if (p.begin("wifi", true)) {
    hostname = p.getString("hostname", "radio");
    p.end();
  }
  if (hostname.length() == 0) hostname = "radio";
  return hostname;
}

// The mode switch fires while STOP is still held (after 2 s). Reboot only once
// it is released: otherwise the new boot sees STOP held and takes it as the
// "force radio mode" rescue request.
static void switchModeAfterRelease(RunMode m) {
  uint32_t t0 = millis();
  while (digitalRead(BTN_STOP_PIN) == LOW && millis() - t0 < 10000) delay(10);
  delay(100);   // debounce the release
  mode_switchTo(m);   // reboots
}

// =============================================================================
//  Radio mode
// =============================================================================
static void playCurrent() {
  int idx = stations_currentIndex();
  if (idx < 0 || idx >= stations_count()) return;
  const Station& st = stations_get(idx);
  display_setStation(st.name, idx, stations_count());
  display_setStreamTitle("");
  // connecttohost() is async: a 'true' here only means the HTTP request was
  // dispatched. Actual playback starts a few audio_loop() iterations later,
  // so we mark the UI as "Connexion..." and let loop() promote to
  // "En cours" once isRunning() becomes true (or back to an error after a
  // timeout if it never does).
  bool ok = audio_play(st.url);
  display_setStatus(ok ? "Connexion..." : "Erreur de connexion");
}

static void changeStation(int delta) {
  int n = stations_count();
  if (n == 0) return;
  int idx = (stations_currentIndex() + delta + n) % n;
  stations_setCurrentIndex(idx);
  playCurrent();
}

static void setupRadio(const String& hostname) {
  // The Bluetooth library is linked in (for Bluetooth mode), which keeps the
  // core from freeing the BT controller's reserved RAM at boot. We don't use
  // BT in this mode, so hand that RAM back to the heap for Wi-Fi + audio.
  esp_bt_controller_mem_release(ESP_BT_MODE_BTDM);

  display_showBoot(hostname.c_str());

  stations_begin();

  // Wi-Fi + web server (also handles captive-portal AP fallback).
  // IMPORTANT: bring Wi-Fi up BEFORE starting the audio task. The audio task
  // runs at priority 2 (higher than the Arduino loopTask) and its tight
  // s_audio.loop() spin competes with the Wi-Fi connect path, causing the
  // 15 s STA timeout to expire and the radio to fall back to AP mode.
  webui_begin();
  display_setWifi(!webui_isApMode(), webui_currentSsidOrIp());

  audio_begin();
  display_setVolume(audio_getVolume(), MAX_VOLUME, false);

  // Show IP on the splash screen for a couple of seconds before switching to
  // the playback UI.
  display_showIP(webui_currentSsidOrIp().c_str());
  delay(2000);

  display_setStatus("Demarrage...");
  display_setStation("Radio", 0, 0);

  if (!webui_isApMode() && stations_count() > 0) {
    playCurrent();
  } else {
    display_setStatus(webui_isApMode()
      ? String("Connectez-vous au Wi-Fi ") + WIFI_AP_SSID
      : String("Aucune station"));
    int idx = stations_currentIndex();
    if (idx >= 0 && idx < stations_count()) {
      display_setStation(stations_get(idx).name, idx, stations_count());
    }
  }
}

static void loopRadio() {
  // Audio MUST be pumped continuously to keep the I2S buffer full.
  audio_loop();

  // Controls
  CtrlEvent ev = controls_poll();
  switch (ev) {
    case CTRL_PREV:       changeStation(-1); break;
    case CTRL_NEXT:       changeStation(+1); break;
    case CTRL_PLAY_PAUSE:
    case CTRL_PLAY_LONG:      // no long-press action in radio mode
      if (audio_isPlaying()) { audio_setMute(!audio_isMuted());
                               display_setVolume(audio_getVolume(), MAX_VOLUME, audio_isMuted()); }
      else                    playCurrent();
      break;
    case CTRL_STOP:
      if (audio_isPlaying() || audio_currentUrl().length()) {
        audio_stop();
        display_setStatus("Arrete");
      }
      break;
    case CTRL_MODE:
      audio_stop();
      display_setStatus("Passage en Bluetooth... relachez STOP");
      display_forceRedraw();
      display_loop();
      switchModeAfterRelease(MODE_BLUETOOTH);
      break;
    default: break;
  }

  // Streaming title from ICY metadata
  static String s_lastTitle;
  const String& t = audio_streamTitle();
  if (t != s_lastTitle) { s_lastTitle = t; display_setStreamTitle(t); }

  // Promote status from "Connexion..." to "En cours" once the audio library
  // has actually started decoding, or to an error after a reasonable timeout.
  static bool     s_wasPlaying = false;
  static uint32_t s_connectStart = 0;
  bool playing = audio_isPlaying();
  if (playing != s_wasPlaying) {
    s_wasPlaying = playing;
    if (playing) {
      display_setStatus("En cours");
      s_connectStart = 0;
    } else {
      // Stream stopped (EOF / disconnect). Note start of new connect attempt.
      s_connectStart = millis();
      display_setStatus(audio_currentUrl().length() ? "Connexion..." : "Arrete");
    }
  } else if (!playing && audio_currentUrl().length()) {
    if (s_connectStart == 0) s_connectStart = millis();
    if (millis() - s_connectStart > 10000) {
      display_setStatus("Erreur de connexion");
      s_connectStart = 0;
    }
  }

  // Wi-Fi status update (cheap; once a second)
  static uint32_t s_lastWifi = 0;
  if (millis() - s_lastWifi > 1000) {
    s_lastWifi = millis();
    display_setWifi(!webui_isApMode(), webui_currentSsidOrIp());
  }

  display_loop();
  webui_loop();
}

// =============================================================================
//  Bluetooth mode
// =============================================================================
static void setupBluetooth(const String& hostname) {
  // Use the hostname with a capital first letter as the Bluetooth name
  // ("radio" -> "Radio"), so the phone shows something friendly.
  String name = hostname;
  name.setCharAt(0, toupper(name.charAt(0)));

  display_setBluetoothMode(name);
  display_setBtState(false, false, "");
  display_setStatus("Demarrage Bluetooth...");
  display_loop();

  bt_begin(name.c_str());
  display_setBtOneTrack(bt_oneTrack());
  display_setStatus("");
}

static void loopBluetooth() {
  bt_loop();

  // A short STOP press only shows a hint (it used to disconnect the phone,
  // which was too easy to trigger by accident). Clear the hint after 2 s.
  static uint32_t s_hintUntil = 0;
  if (s_hintUntil && (int32_t)(millis() - s_hintUntil) >= 0) {
    s_hintUntil = 0;
    display_setStatus("");
  }

  switch (controls_poll()) {
    case CTRL_PREV:       bt_prev();       break;
    case CTRL_NEXT:       bt_next();       break;
    case CTRL_PLAY_PAUSE: bt_playPause();  break;
    case CTRL_STOP:
      display_setStatus("Maintenir STOP 2 s pour le mode radio");
      s_hintUntil = millis() + 2000;
      break;
    case CTRL_PLAY_LONG:
      bt_setOneTrack(!bt_oneTrack());
      display_setBtOneTrack(bt_oneTrack());
      display_setStatus(bt_oneTrack()
        ? "Une piste a la fois : pause a la fin de chaque piste"
        : "Lecture continue");
      s_hintUntil = millis() + 2500;
      break;
    case CTRL_MODE:
      bt_disconnect();
      display_setStatus("Passage en radio... relachez STOP");
      display_loop();
      switchModeAfterRelease(MODE_RADIO);
      break;
    default: break;
  }

  // Connection / playback state and track info, polled 4x per second.
  static uint32_t s_lastPoll = 0;
  if (millis() - s_lastPoll > 250) {
    s_lastPoll = millis();
    display_setBtState(bt_isConnected(), bt_isPlaying(), bt_peerName());
    String title, artist;
    if (bt_takeMetadata(title, artist)) display_setBtTrack(title, artist);
  }

  display_loop();
  delay(10);
}

// =============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println(F("\n[Radio] boot"));

  // Silence the harmless "nvs_open failed: NOT_FOUND" error logged by
  // Preferences when opening a non-existent namespace read-only (happens
  // on a freshly-erased chip until the first write creates the namespace).
  esp_log_level_set("nvs", ESP_LOG_NONE);

  // Buttons first: holding STOP at power-up forces Radio mode.
  controls_begin();
  RunMode mode = mode_load();
  if (controls_stopHeldAtBoot() && mode != MODE_RADIO) {
    Serial.println(F("[Mode] STOP held at boot -> forcing radio mode"));
    mode_save(MODE_RADIO);
    mode = MODE_RADIO;
  }
  Serial.printf("[Mode] %s\n", mode_name(mode));

  // Restore display backlight
  uint8_t bl = DEFAULT_BACKLIGHT;
  {
    Preferences p;
    if (p.begin("radio", true)) {
      bl = p.getUChar("bl", DEFAULT_BACKLIGHT);
      p.end();
    }
  }
  // In Bluetooth mode the Bluetooth stack needs the RAM that the full-screen
  // off-screen canvas would take, so draw straight to the panel instead.
  display_begin(/*allowCanvas=*/mode == MODE_RADIO);
  display_setBacklight(bl);

  String hostname = loadHostname();
  if (mode == MODE_BLUETOOTH) setupBluetooth(hostname);
  else                        setupRadio(hostname);
}

void loop() {
  if (mode_get() == MODE_BLUETOOTH) loopBluetooth();
  else                              loopRadio();
}
