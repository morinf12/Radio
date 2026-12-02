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

class I2SPrint : public Print {
public:
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* buf, size_t len) override {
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

struct Lock {
  Lock()  { if (s_mux) xSemaphoreTake(s_mux, portMAX_DELAY); }
  ~Lock() { if (s_mux) xSemaphoreGive(s_mux); }
};

static void onMetadata(uint8_t id, const uint8_t* text) {
  String v = text ? String((const char*)text) : String();
  Lock lk;
  if      (id == ESP_AVRC_MD_ATTR_TITLE)  s_title  = v;
  else if (id == ESP_AVRC_MD_ATTR_ARTIST) s_artist = v;
  else return;
  s_metaDirty = true;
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
      p.end();
    } else {
      s_savedVol = 76;
    }
  }

  i2sBegin();

  s_sink.set_avrc_metadata_attribute_mask(ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST);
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

void bt_loop() {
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
  return s_sink.is_connected() &&
         s_sink.get_audio_state() == ESP_A2D_AUDIO_STATE_STARTED;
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
  if (bt_isPlaying()) s_sink.pause();
  else                s_sink.play();
}
void bt_next()       { if (s_sink.is_connected()) s_sink.next(); }
void bt_prev()       { if (s_sink.is_connected()) s_sink.previous(); }
void bt_disconnect() { if (s_sink.is_connected()) s_sink.disconnect(); }

uint8_t bt_getVolume() {
  int v = s_sink.get_volume();
  if (v < 0) v = 0;
  if (v > 127) v = 127;
  return (uint8_t)((v * MAX_VOLUME + 63) / 127);
}
