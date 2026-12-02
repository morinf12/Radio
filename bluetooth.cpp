#include "bluetooth.h"
#include "config.h"
#include <Preferences.h>
#include <driver/i2s.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "BluetoothA2DPSink.h"

// -----------------------------------------------------------------------------
//  I2S output
// -----------------------------------------------------------------------------
// We drive the PCM5102 ourselves with the legacy ESP-IDF I2S driver (the same
// one ESP32-audioI2S uses in radio mode) and hand the A2DP library a Print
// that writes decoded PCM (16-bit stereo) straight into the I2S DMA buffers.
// This keeps us independent of the library's own I2S back-ends.
static const i2s_port_t I2S_PORT = I2S_NUM_0;

// While true, decoded audio is dropped (DMA plays silence). Used to hide the
// first moments of the next track while we ask the phone to pause.
static volatile bool s_outMuted = false;
// Last time the phone sent audio data (muted or not). Used to double-check
// the AVRCP play status, which some phones don't update reliably.
static volatile uint32_t s_lastDataMs = 0;
// Last time the phone sent audible (non-silent) audio. This is the ground
// truth for "playing": AVRCP play-status notifications proved unreliable
// (missed or stale after a skip while paused).
static volatile uint32_t s_lastSoundMs = 0;

class I2SPrint : public Print {
public:
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* buf, size_t len) override {
    uint32_t now = millis();
    s_lastDataMs = now;
    const int16_t* smp = (const int16_t*)buf;
    size_t n = len / 2;
    for (size_t i = 0; i < n; i += 8) {
      int16_t v = smp[i];
      if (v > 32 || v < -32) { s_lastSoundMs = now; break; }
    }
    if (s_outMuted) return len;
    size_t written = 0;
    i2s_write(I2S_PORT, buf, len, &written, portMAX_DELAY);
    return written;
  }
};

static I2SPrint          s_out;
static BluetoothA2DPSink s_sink(s_out);

static void i2sBegin() {
  i2s_config_t cfg = {};
  cfg.mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX);
  cfg.sample_rate          = 44100;
  cfg.bits_per_sample      = I2S_BITS_PER_SAMPLE_16BIT;
  cfg.channel_format       = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.intr_alloc_flags     = 0;
  cfg.dma_buf_count        = 8;
  cfg.dma_buf_len          = 256;
  cfg.use_apll             = false;
  cfg.tx_desc_auto_clear   = true;     // output silence on underrun, no buzz
  cfg.fixed_mclk           = 0;
  esp_err_t err = i2s_driver_install(I2S_PORT, &cfg, 0, nullptr);
  if (err != ESP_OK) Serial.printf("[BT] i2s_driver_install failed: %d\n", err);

  i2s_pin_config_t pins = {};
  pins.mck_io_num   = I2S_PIN_NO_CHANGE;   // PCM5102 uses its internal PLL
  pins.bck_io_num   = I2S_BCLK_PIN;
  pins.ws_io_num    = I2S_LRC_PIN;
  pins.data_out_num = I2S_DOUT_PIN;
  pins.data_in_num  = I2S_PIN_NO_CHANGE;
  i2s_set_pin(I2S_PORT, &pins);
  i2s_zero_dma_buffer(I2S_PORT);
}

// -----------------------------------------------------------------------------
//  State shared with Bluetooth callbacks (they run on the BT task)
// -----------------------------------------------------------------------------
static SemaphoreHandle_t s_mux = nullptr;
static String            s_title, s_artist;
static volatile bool     s_metaDirty = false;
static String            s_name;

static volatile uint32_t s_volChangedAt = 0;   // 0 = nothing to save
static int               s_savedVol = -1;

// ---- Track / playback tracking (AVRCP) for one-track mode ------------------
static bool              s_oneTrack     = false;
static volatile int      s_avrcStatus   = -1;     // esp_avrc_playback_stat_t, -1 = unknown
static volatile uint32_t s_trackLenMs   = 0;      // 0 = unknown
static volatile uint32_t s_posMs        = 0xFFFFFFFF;  // unknown
static volatile bool     s_trackEvent   = false;  // a track change happened
static volatile bool     s_trackEnded   = false;  // ... and it was a natural end
static volatile uint32_t s_ourSkipAt    = 0;      // last next/prev sent by us
static uint32_t          s_holdUntil    = 0;      // keep the phone paused until
static uint32_t          s_lastPauseCmd = 0;
static uint32_t          s_lastPlayCmd  = 0;

struct Lock {
  Lock()  { if (s_mux) xSemaphoreTake(s_mux, portMAX_DELAY); }
  ~Lock() { if (s_mux) xSemaphoreGive(s_mux); }
};

static void onMetadata(uint8_t id, const uint8_t* text) {
  String v = text ? String((const char*)text) : String();
  Lock lk;
  if      (id == ESP_AVRC_MD_ATTR_TITLE)  s_title  = v;
  else if (id == ESP_AVRC_MD_ATTR_ARTIST) s_artist = v;
  else if (id == ESP_AVRC_MD_ATTR_PLAYING_TIME) { s_trackLenMs = (uint32_t)v.toInt(); return; }
  else return;
  s_metaDirty = true;
}

static void onPlayStatus(esp_avrc_playback_stat_t st) {
  s_avrcStatus = (int)st;
  Serial.printf("[BT] phone play status: %d (0=stop 1=play 2=pause)\n", (int)st);
}

static void onPlayPos(uint32_t posMs) {
  s_posMs = posMs;
}

// Runs on the BT task when the phone moves to another track. Decide here,
// before the new track's metadata/position arrive, whether the old track
// simply reached its end (vs. a skip from our buttons or the phone's screen).
static void onTrackChange(uint8_t* /*id*/) {
  uint32_t now = millis();
  bool ourSkip = s_ourSkipAt && now - s_ourSkipAt < 3000;
  uint32_t len = s_trackLenMs, pos = s_posMs;
  bool ended;
  if (ourSkip)                              ended = false;
  else if (len > 0 && pos != 0xFFFFFFFF)    ended = pos + 4000 >= len;  // was near the end
  else                                      ended = true;   // app gives no position: assume end
  s_trackEnded = ended;
  s_trackEvent = true;
  Serial.printf("[BT] track change: pos=%d len=%u ourSkip=%d -> %s\n",
                pos == 0xFFFFFFFF ? -1 : (int)pos, (unsigned)len, ourSkip,
                ended ? "end of track" : "skip");
  s_posMs = 0xFFFFFFFF;
  s_trackLenMs = 0;
}

static void onSampleRate(uint16_t rate) {
  Serial.printf("[BT] sample rate %u Hz\n", rate);
  i2s_set_sample_rates(I2S_PORT, rate);
}

static void onVolumeChange(int /*vol*/) {
  s_volChangedAt = millis() | 1;   // never 0
}

static void onConnState(esp_a2d_connection_state_t state, void*) {
  if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
    Lock lk;
    s_title = ""; s_artist = ""; s_metaDirty = true;
    i2s_zero_dma_buffer(I2S_PORT);
  }
}

// -----------------------------------------------------------------------------
//  Public API
// -----------------------------------------------------------------------------
void bt_begin(const char* deviceName) {
  s_mux  = xSemaphoreCreateMutex();
  s_name = deviceName && *deviceName ? deviceName : "Radio";

  // AVRCP absolute volume is 0..127. Default ~60 %.
  {
    Preferences p;
    if (p.begin("radio", true)) {
      s_savedVol = p.getUChar("btvol", 76);
      s_oneTrack = p.getBool("bt1trk", false);
      p.end();
    } else {
      s_savedVol = 76;
    }
  }

  i2sBegin();

  s_sink.set_avrc_metadata_attribute_mask(ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST |
                                         ESP_AVRC_MD_ATTR_PLAYING_TIME);
  s_sink.set_avrc_rn_playstatus_callback(onPlayStatus);
  s_sink.set_avrc_rn_play_pos_callback(onPlayPos, 1);
  s_sink.set_avrc_rn_track_change_callback(onTrackChange);
  s_sink.set_avrc_metadata_callback(onMetadata);
  s_sink.set_sample_rate_callback(onSampleRate);
  s_sink.set_on_volumechange(onVolumeChange);
  s_sink.set_on_connection_state_changed(onConnState);

  // auto_reconnect = true: on boot, reconnect to the last paired phone.
  s_sink.start(s_name.c_str(), true);
  s_sink.set_volume((uint8_t)s_savedVol);

  Serial.printf("[BT] A2DP sink '%s' started, free heap %u\n",
                s_name.c_str(), (unsigned)ESP.getFreeHeap());
}

// Send pause/play and assume it worked until the phone says otherwise: the
// phone doesn't always notify a play-status change it made at our request,
// which left the status stuck on "playing" after a skip while paused.
static void cmdPause() {
  Serial.println(F("[BT] -> pause"));
  s_sink.pause();
  s_lastPauseCmd = millis();
  s_lastPlayCmd  = 0;
}
static void cmdPlay() {
  Serial.println(F("[BT] -> play"));
  s_sink.play();
  s_lastPlayCmd  = millis();
  s_lastPauseCmd = 0;
}

static void holdPaused(uint32_t ms) {
  s_outMuted  = true;
  s_holdUntil = millis() + ms;
  if (s_holdUntil == 0) s_holdUntil = 1;
}

void bt_loop() {
  uint32_t now = millis();

  // One-track mode: the track ended by itself -> pause on the next one.
  if (s_trackEvent) {
    s_trackEvent = false;
    if (s_oneTrack && s_trackEnded && s_sink.is_connected()) {
      Serial.println(F("[BT] end of track -> pause (one-track mode)"));
      holdPaused(4000);
      cmdPause();
    }
  }

  // While holding, re-send pause if the phone (re)starts playing, e.g. after
  // a next/prev sent while paused. Output stays muted meanwhile.
  if (s_holdUntil) {
    if ((int32_t)(now - s_holdUntil) >= 0) {
      s_holdUntil = 0;
      s_outMuted  = false;
    } else if (bt_isPlaying() && now - s_lastPauseCmd > 400) {
      cmdPause();
    }
  }

  // Persist the volume once it has been stable for 3 s (avoid NVS wear while
  // the user is dragging the slider on the phone).
  uint32_t t = s_volChangedAt;
  if (t && millis() - t > 3000) {
    s_volChangedAt = 0;
    int v = s_sink.get_volume();
    if (v != s_savedVol && v >= 0 && v <= 127) {
      Preferences p;
      if (p.begin("radio", false)) { p.putUChar("btvol", (uint8_t)v); p.end(); }
      s_savedVol = v;
    }
  }
}

bool bt_isConnected() { return s_sink.is_connected(); }

bool bt_isPlaying() {
  if (!s_sink.is_connected()) return false;
  uint32_t now = millis();
  // Just asked: assume the command took effect while the audio catches up.
  if (s_lastPauseCmd && now - s_lastPauseCmd < 1000) return false;
  if (s_lastPlayCmd  && now - s_lastPlayCmd  < 2500) return true;
  // Otherwise: playing = we received audible sound in the last 1.5 s.
  return now - s_lastSoundMs < 1500;
}

String bt_peerName() {
  if (!s_sink.is_connected()) return String();
  const char* n = s_sink.get_peer_name();
  return n ? String(n) : String();
}

const String& bt_deviceName() { return s_name; }

bool bt_takeMetadata(String& title, String& artist) {
  if (!s_metaDirty) return false;
  Lock lk;
  title  = s_title;
  artist = s_artist;
  s_metaDirty = false;
  return true;
}

void bt_playPause() {
  if (!s_sink.is_connected()) return;
  if (bt_isPlaying()) {
    cmdPause();
  } else {
    s_holdUntil = 0;          // the user wants to play: stop holding
    s_outMuted  = false;
    cmdPlay();
  }
}

static void skip(bool forward) {
  if (!s_sink.is_connected()) return;
  s_ourSkipAt = millis() | 1;
  if (!bt_isPlaying()) holdPaused(5000);   // paused: stay paused on the new track
  if (forward) s_sink.next(); else s_sink.previous();
}
void bt_next() { skip(true); }
void bt_prev() { skip(false); }

bool bt_oneTrack() { return s_oneTrack; }
void bt_setOneTrack(bool on) {
  s_oneTrack = on;
  Preferences p;
  if (p.begin("radio", false)) { p.putBool("bt1trk", on); p.end(); }
}
void bt_disconnect() { if (s_sink.is_connected()) s_sink.disconnect(); }

uint8_t bt_getVolume() {
  int v = s_sink.get_volume();
  if (v < 0) v = 0;
  if (v > 127) v = 127;
  return (uint8_t)((v * MAX_VOLUME + 63) / 127);
}
