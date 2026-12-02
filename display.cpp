#include "display.h"
#include "config.h"
#include "audio_player.h"
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Fonts/FreeSansBold24pt7b.h>
#include <SPI.h>
#include <esp_heap_caps.h>

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

// On classic ESP32, FSPI is SPI1 - which is the on-chip flash bus. Binding
// the TFT to it deadlocks the CPU on the first SPI transaction. Use HSPI
// (SPI2) instead, which is the standard user SPI on this part. On S2/S3
// FSPI happens to be SPI2 as well, so HSPI is a safe choice on both.
static SPIClass s_spi(HSPI);
static Adafruit_ST7789 s_tft(&s_spi, TFT_CS_PIN, TFT_DC_PIN, TFT_RST_PIN);

// ---------------- Off-screen framebuffer (PSRAM) -----------------------------
// All drawing happens in a 16-bit canvas that lives in PSRAM, then the full
// frame is pushed to the panel in a single SPI transaction. This removes the
// flicker / tearing you'd otherwise see while individual rectangles and text
// glyphs are drawn one by one directly on the TFT.
//
// 280 * 240 * 2 = 134 400 bytes -> easily fits in the 2 MB PSRAM of the
// Wemos S2 Mini.
class PSCanvas16 : public GFXcanvas16 {
public:
  PSCanvas16(uint16_t w, uint16_t h)
    : GFXcanvas16(w, h, /*allocate_buffer=*/false) {
    size_t bytes = (size_t)w * (size_t)h * 2;
    // Prefer PSRAM; only fall back to internal RAM if there's plenty of it
    // free (this board is a no-PSRAM ESP32 with ~290 KB heap at boot, and a
    // 134 KB canvas would starve WiFi+audio). Refuse the allocation otherwise
    // and let display_begin() switch to direct-to-panel rendering.
    buffer = (uint16_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!buffer) {
      size_t freeRam = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
      if (freeRam > bytes + 80 * 1024) {
        buffer = (uint16_t*)malloc(bytes);
      }
    }
    if (buffer) memset(buffer, 0, bytes);
    buffer_owned = false;   // long-lived, never destroyed
  }
  bool ok() const { return buffer != nullptr; }
};

static PSCanvas16* s_canvas = nullptr;
static Adafruit_GFX* s_gfx = nullptr;     // points at canvas if allocated, else &s_tft
#define g (*s_gfx)               // drawing target

static String  s_station = "";
static int     s_idx = 0, s_total = 0;
static String  s_title = "";
static String  s_status = "";
static String  s_wifi = "";
static bool    s_wifiOk = false;
static uint8_t s_vol = 0, s_volMax = MAX_VOLUME;
static bool    s_muted = false;

static uint8_t s_backlight = DEFAULT_BACKLIGHT;
static bool    s_dirty = true;
static int     s_titleScroll = 0;
static uint32_t s_lastScroll = 0;
static bool    s_titleOverflows = false;  // true when title is wider than screen (needs scrolling)

// Bluetooth mode state
static bool    s_btMode      = false;
static String  s_btName      = "";
static bool    s_btConnected = false;
static bool    s_btPlaying   = false;
static String  s_btPeer      = "";
static String  s_btTitle     = "";
static String  s_btArtist    = "";
static bool    s_btOneTrack  = false;

#define TITLE_AREA_Y       170
#define TITLE_AREA_H        24
#define TITLE_FONT_W        12     // textSize 2 -> 6*2 px wide

// Use the full panel area (corners are not visibly clipped on this unit).
#define MARGIN              0
#define SAFE_X              MARGIN
#define SAFE_Y              MARGIN
#define SAFE_W              (TFT_WIDTH  - 2 * MARGIN)
#define SAFE_H              (TFT_HEIGHT - 2 * MARGIN)

static void applyBacklight() {
#ifdef DISPLAY_DISABLED
  return;
#elif defined(TFT_BL_PIN) && TFT_BL_PIN >= 0
  // Simple PWM via ledc (channel 0).
  static bool s_init = false;
  if (!s_init) {
    ledcSetup(0, 5000, 8);
    ledcAttachPin(TFT_BL_PIN, 0);
    s_init = true;
  }
  uint32_t duty = map(s_backlight, 0, 100, 0, 255);
  ledcWrite(0, duty);
#endif
}

// Push the PSRAM canvas to the panel as a single bitmap blit. Adafruit_SPITFT
// turns this into one setAddrWindow() + a streamed writePixels(), so there is
// no visible "drawing in progress" flicker on the screen. When no canvas is
// available we drew directly to the panel and this is a no-op.
static void flush() {
  if (!s_canvas || !s_canvas->getBuffer()) return;
  s_tft.startWrite();
  s_tft.setAddrWindow(0, 0, TFT_WIDTH, TFT_HEIGHT);
  s_tft.writePixels(s_canvas->getBuffer(), (uint32_t)TFT_WIDTH * TFT_HEIGHT);
  s_tft.endWrite();
}

void display_begin(bool allowCanvas) {
#ifdef DISPLAY_DISABLED
  // TFT not wired - skip all SPI / panel init. The rest of the firmware
  // (Wi-Fi, audio, web UI, buttons) still uses the display_setXxx() setters
  // to update internal state, but no pixels are pushed anywhere.
  Serial.println(F("[Display] DISABLED (DISPLAY_DISABLED set in config.h)"));
  return;
#endif
  // Bind FSPI to the actual TFT wiring before initialising the panel.
  s_spi.begin(TFT_SCLK_PIN, -1, TFT_MOSI_PIN, TFT_CS_PIN);

  // Full hardware reset of the ST7789 controller. The MCU may have rebooted
  // (watchdog / software restart) while the panel kept its state, leaving GRAM
  // and registers inconsistent. Pulsing RST clears that.
  pinMode(TFT_RST_PIN, OUTPUT);
  digitalWrite(TFT_RST_PIN, HIGH); delay(5);
  digitalWrite(TFT_RST_PIN, LOW);  delay(20);
  digitalWrite(TFT_RST_PIN, HIGH); delay(150);

  // Panel native resolution is 240 x 280 (portrait); the logical orientation
  // is selected below via setRotation().
  s_tft.init(240, 280, SPI_MODE0);
  s_tft.setSPISpeed(40000000);
  s_tft.setRotation(TFT_ROTATION);
  s_tft.fillScreen(COL_BG);

  // Off-screen framebuffer in PSRAM. The canvas itself has no rotation set;
  // it is laid out in the same orientation the panel uses after setRotation(),
  // so its (0,0) maps directly to the TFT's (0,0).
  if (!s_canvas && allowCanvas) s_canvas = new PSCanvas16(TFT_WIDTH, TFT_HEIGHT);
  if (s_canvas && s_canvas->ok()) {
    s_gfx = s_canvas;
    Serial.println(F("[Display] using off-screen canvas"));
  } else {
    // No PSRAM and not enough internal RAM for a full-screen canvas. Draw
    // directly to the panel - a touch of flicker, but it boots.
    s_gfx = &s_tft;
    Serial.println(F("[Display] no canvas - drawing direct to panel"));
  }
  g.fillScreen(COL_BG);

  applyBacklight();
  display_forceRedraw();
}

// ---------------- Splash screen ---------------------------------------------
void display_showBoot(const char* hostname) {
  if (!s_canvas) return;   // DISPLAY_DISABLED or PSRAM alloc failed
  g.fillScreen(COL_BG);
  g.setTextWrap(false);

  // Title
  g.setTextColor(COL_ACCENT);
  g.setTextSize(4);
  int16_t bx, by; uint16_t bw, bh;
  g.getTextBounds("Radio", 0, 0, &bx, &by, &bw, &bh);
  g.setCursor((TFT_WIDTH - (int16_t)bw) / 2, SAFE_Y + 30);
  g.print("Radio");

  // Hostname (centered)
  if (hostname && *hostname) {
    g.setTextColor(COL_FG);
    g.setTextSize(2);
    g.getTextBounds(hostname, 0, 0, &bx, &by, &bw, &bh);
    g.setCursor((TFT_WIDTH - (int16_t)bw) / 2, SAFE_Y + 90);
    g.print(hostname);
  }

  // Firmware version (small, bottom)
  g.setTextColor(COL_MUTED);
  g.setTextSize(1);
  const char* ver = FW_VERSION;
  g.getTextBounds(ver, 0, 0, &bx, &by, &bw, &bh);
  g.setCursor((TFT_WIDTH - (int16_t)bw) / 2, SAFE_Y + SAFE_H - 12);
  g.print(ver);

  flush();
  // Mark the main UI dirty so it repaints fully when we leave the splash.
  s_dirty = true;
}

void display_showIP(const char* ip) {
  if (!ip || !*ip) return;
  if (!s_canvas) return;   // DISPLAY_DISABLED or PSRAM alloc failed
  g.fillRect(SAFE_X, 140, SAFE_W, 30, COL_BG);
  g.setTextColor(COL_OK);
  g.setTextSize(2);
  int16_t bx, by; uint16_t bw, bh;
  g.getTextBounds(ip, 0, 0, &bx, &by, &bw, &bh);
  g.setCursor((TFT_WIDTH - (int16_t)bw) / 2, 145);
  g.print(ip);
  flush();
  s_dirty = true;
}

void display_setStation(const String& name, int index, int total) {
  if (name != s_station || index != s_idx || total != s_total) {
    s_station = name; s_idx = index; s_total = total; s_dirty = true;
  }
}
void display_setStreamTitle(const String& title) {
  if (title != s_title) { s_title = title; s_titleScroll = 0; s_dirty = true; }
}
void display_setVolume(uint8_t v, uint8_t maxV, bool muted) {
  if (v != s_vol || maxV != s_volMax || muted != s_muted) {
    s_vol = v; s_volMax = maxV; s_muted = muted; s_dirty = true;
  }
}
void display_setStatus(const String& s) {
  if (s != s_status) { s_status = s; s_dirty = true; }
}
void display_setWifi(bool connected, const String& ssidOrIp) {
  if (connected != s_wifiOk || ssidOrIp != s_wifi) {
    s_wifiOk = connected; s_wifi = ssidOrIp; s_dirty = true;
  }
}

void display_setBacklight(uint8_t pct) {
  if (pct > 100) pct = 100;
  s_backlight = pct;
  applyBacklight();
}
uint8_t display_getBacklight() { return s_backlight; }
void    display_forceRedraw()  { s_dirty = true; }

void display_setBluetoothMode(const String& deviceName) {
  s_btMode = true;
  s_btName = deviceName;
  s_dirty  = true;
}
void display_setBtState(bool connected, bool playing, const String& peerName) {
  if (connected != s_btConnected || playing != s_btPlaying || peerName != s_btPeer) {
    s_btConnected = connected; s_btPlaying = playing; s_btPeer = peerName;
    if (!connected) { s_btTitle = ""; s_btArtist = ""; }
    s_dirty = true;
  }
}
void display_setBtOneTrack(bool on) {
  if (on != s_btOneTrack) { s_btOneTrack = on; s_dirty = true; }
}
void display_setBtTrack(const String& title, const String& artist) {
  if (title != s_btTitle || artist != s_btArtist) {
    s_btTitle = title; s_btArtist = artist; s_dirty = true;
  }
}

// The built-in 5x7 GFX font is plain ASCII: fold UTF-8 accents (French titles,
// typographic quotes...) to their closest ASCII equivalent so they don't show
// up as garbage.
static String asciiFold(const String& in) {
  // U+00C0 .. U+00FF
  static const char LATIN1[] =
    "AAAAAAACEEEEIIII" "DNOOOOOxOUUUUYPs"
    "aaaaaaaceeeeiiii" "dnooooo/ouuuuypy";
  String out;
  out.reserve(in.length());
  const char* s = in.c_str();
  while (*s) {
    uint8_t c = (uint8_t)*s;
    if (c < 0x80) { out += (char)c; s++; continue; }
    if ((c & 0xE0) == 0xC0 && s[1]) {
      uint16_t cp = ((c & 0x1F) << 6) | (s[1] & 0x3F);
      if (cp >= 0xC0 && cp <= 0xFF) out += LATIN1[cp - 0xC0];
      else if (cp == 0x152)         out += "OE";
      else if (cp == 0x153)         out += "oe";
      else if (cp == 0xA0)          out += ' ';
      s += 2; continue;
    }
    if ((c & 0xF0) == 0xE0 && s[1] && s[2]) {
      uint16_t cp = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
      if      (cp == 0x2018 || cp == 0x2019) out += '\'';
      else if (cp == 0x201C || cp == 0x201D) out += '"';
      else if (cp == 0x2013 || cp == 0x2014) out += '-';
      else if (cp == 0x2026)                 out += "...";
      s += 3; continue;
    }
    if ((c & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) { s += 4; continue; }  // emoji
    s++;   // stray byte
  }
  return out;
}

// Word-wrapped text with the current text size. Last line gets "..." when the
// text doesn't fit. Returns the number of lines drawn.
static int drawWrapped(const String& text, int x, int y, int maxChars,
                       int maxLines, int lineH) {
  int start = 0, n = text.length(), lines = 0;
  while (start < n && lines < maxLines) {
    while (start < n && text[start] == ' ') start++;
    if (start >= n) break;
    String line;
    int end = start + maxChars;
    if (end >= n) { line = text.substring(start); start = n; }
    else {
      int brk = text.lastIndexOf(' ', end);
      if (brk <= start) brk = end;           // single long word: hard cut
      line = text.substring(start, brk);
      start = brk;
    }
    if (lines == maxLines - 1 && start < n) {
      if ((int)line.length() > maxChars - 3) line = line.substring(0, maxChars - 3);
      line += "...";
    }
    g.setCursor(x, y + lines * lineH);
    g.print(line);
    lines++;
  }
  return lines;
}

static void drawHeader() {
  g.fillRoundRect(SAFE_X, SAFE_Y, SAFE_W, 32, 6, COL_ACCENT);
  g.setTextColor(0xFFFF);
  g.setTextSize(2);
  g.setCursor(SAFE_X + 23, SAFE_Y + 8);
  g.print(s_btMode ? "Bluetooth" : "Radio");
  g.setTextSize(1);
  if (s_btMode) {
    g.setCursor(SAFE_X + SAFE_W - 70, SAFE_Y + 4);
    g.print(s_btOneTrack ? "BT  1 piste" : "BT");
    g.setCursor(SAFE_X + SAFE_W - 70, SAFE_Y + 16);
    g.print(s_btConnected ? "Connecte" : "En attente");
    return;
  }
  // Wi-Fi indicator (right side)
  g.setCursor(SAFE_X + SAFE_W - 70, SAFE_Y + 4);
  g.print(s_wifiOk ? "WiFi OK" : "AP mode");
  g.setCursor(SAFE_X + SAFE_W - 70, SAFE_Y + 16);
  g.print(s_wifi.substring(0, 10));
}

static void drawStationCard() {
  int x = SAFE_X;
  int y = SAFE_Y + 36;
  int w = SAFE_W;
  const int h = 128;
  g.fillRoundRect(x, y, w, h, 8, COL_CARD);
  g.drawRoundRect(x, y, w, h, 8, 0x2186);

  g.setTextColor(COL_MUTED);
  g.setTextSize(1);
  g.setCursor(x + 8, y + 6);
  char buf[24];
  snprintf(buf, sizeof(buf), "STATION  %d / %d", s_idx + 1, s_total);
  g.print(buf);

  // Station name - rendered with a real vector-style GFX font for elegance.
  // FreeSansBold24pt7b is ~33 px cap-height at scale 1; we auto-scale
  // (2 -> ~66 px, 3 -> ~99 px) to fill the card while staying inside it.
  // Expected format: numeric channel "XX.X" to "XXX.X" (4-5 chars).
  g.setTextColor(COL_FG);
  g.setFont(&FreeSansBold24pt7b);
  int16_t bx, by; uint16_t bw, bh;
  const uint8_t maxStationSize = 3;
  const uint8_t minStationSize = 1;
  uint8_t sz = maxStationSize;
  const int availW = w - 16;
  const int availH = h - 24;            // header row above, no status row below
  while (sz > minStationSize) {
    g.setTextSize(sz);
    g.getTextBounds(s_station, 0, 0, &bx, &by, &bw, &bh);
    if ((int)bw <= availW && (int)bh <= availH) break;
    sz--;
  }
  g.setTextSize(sz);
  g.getTextBounds(s_station, 0, 0, &bx, &by, &bw, &bh);
  int16_t boxLeft = x + (w - (int16_t)bw) / 2;
  int16_t boxTop  = y + 18 + (availH - (int16_t)bh) / 2;
  g.setCursor(boxLeft - bx, boxTop - by);
  g.print(s_station);
  g.setFont();        // restore default 5x7 font for the rest of the UI
  g.setTextSize(1);
}

// Bluetooth mode card: waiting-for-phone screen, or the current track.
static void drawBtCard() {
  int x = SAFE_X;
  int y = SAFE_Y + 36;
  int w = SAFE_W;
  const int h = 128;
  g.fillRoundRect(x, y, w, h, 8, COL_CARD);
  g.drawRoundRect(x, y, w, h, 8, 0x2186);
  g.setTextWrap(false);

  g.setTextColor(COL_MUTED);
  g.setTextSize(1);
  g.setCursor(x + 8, y + 6);
  g.print("BLUETOOTH");
  if (s_btConnected && s_btPeer.length()) {
    g.print("  -  ");
    g.print(asciiFold(s_btPeer).substring(0, 30));
  }

  const int maxChars = (w - 16) / 12;     // text size 2 = 12 px per char

  if (s_status.length()) {                // transient message (switching...)
    g.setTextSize(2);
    g.setTextColor(COL_FG);
    drawWrapped(asciiFold(s_status), x + 8, y + 40, maxChars, 3, 22);
    g.setTextSize(1);
    return;
  }

  if (!s_btConnected) {
    g.setTextSize(2);
    g.setTextColor(COL_FG);
    g.setCursor(x + 8, y + 30); g.print("En attente d'un");
    g.setCursor(x + 8, y + 52); g.print("appareil...");
    g.setTextSize(1);
    g.setTextColor(COL_MUTED);
    g.setCursor(x + 8, y + 90);  g.print("Associer : ");
    g.setTextColor(COL_OK);      g.print(asciiFold(s_btName));
    g.setTextColor(COL_MUTED);
    g.setCursor(x + 8, y + 106); g.print("STOP 2 s : retour au mode radio");
    return;
  }

  String title = asciiFold(s_btTitle);
  if (!title.length()) title = s_btPlaying ? "Lecture" : "Connecte";
  g.setTextSize(2);
  g.setTextColor(COL_FG);
  drawWrapped(title, x + 8, y + 24, maxChars, 3, 22);
  if (s_btArtist.length()) {
    g.setTextColor(COL_MUTED);
    drawWrapped(asciiFold(s_btArtist), x + 8, y + 98, maxChars, 1, 22);
  }
  g.setTextSize(1);
}

// ---------------- Transport icons (PLAY / PAUSE / STOP) ----------------------
// Three centered glyphs below the station card. The icon matching the current
// playback state is highlighted; the others are drawn in a dim "inactive"
// color so the user immediately sees the mode.
enum TransportState { TS_STOP = 0, TS_PAUSE, TS_PLAY };

static TransportState currentTransport() {
  if (s_btMode) {
    if (!s_btConnected) return TS_STOP;
    return s_btPlaying ? TS_PLAY : TS_PAUSE;
  }
  if (!audio_isPlaying()) {
    // Not actively decoding: STOP unless we are mid-connect with a URL set.
    if (audio_currentUrl().length() == 0) return TS_STOP;
    return TS_STOP;
  }
  return audio_isMuted() ? TS_PAUSE : TS_PLAY;
}

static void drawTransportIcons() {
  const int iconY = 178;
  const int iconH = 44;
  const int iconW = 44;
  const int slotW = SAFE_W / 3;
  TransportState st = currentTransport();

  const uint16_t COL_ICON_OFF = 0x3186;   // dim slate
  const uint16_t COL_ICON_ON  = COL_ACCENT;

  for (int i = 0; i < 3; i++) {
    bool active = ((int)st == i);
    uint16_t col = active ? COL_ICON_ON : COL_ICON_OFF;
    int cx = SAFE_X + slotW * i + slotW / 2;
    int x0 = cx - iconW / 2;
    int y0 = iconY;

    // Subtle highlight ring behind the active icon.
    if (active) {
      g.fillRoundRect(x0 - 6, y0 - 6, iconW + 12, iconH + 12, 8, COL_CARD);
    }

    if (i == TS_STOP) {
      // Filled square (rounded slightly for a softer look).
      g.fillRoundRect(x0 + 4, y0 + 4, iconW - 8, iconH - 8, 4, col);
    } else if (i == TS_PAUSE) {
      // Two vertical bars.
      int barW = 10;
      int barH = iconH - 8;
      int gap  = 8;
      int totalW = barW * 2 + gap;
      int bx0 = cx - totalW / 2;
      g.fillRoundRect(bx0,                 y0 + 4, barW, barH, 2, col);
      g.fillRoundRect(bx0 + barW + gap,    y0 + 4, barW, barH, 2, col);
    } else {
      // Right-pointing triangle (play).
      int tx = x0 + 8;
      int ty = y0 + 4;
      int th = iconH - 8;
      int tw = iconW - 14;
      g.fillTriangle(tx,        ty,
                     tx,        ty + th,
                     tx + tw,   ty + th / 2,
                     col);
    }
  }
}

void display_loop() {
#ifdef DISPLAY_DISABLED
  return;
#endif
  // While audio is actively streaming, freeze the TFT entirely *only* when we
  // would otherwise push a full-frame blit. A canvas blit takes ~27 ms over
  // SPI at 40 MHz and starves the I2S DMA feeder, causing audible drop-outs.
  // In direct-to-panel mode (no canvas) the per-element draws are short, so
  // we let them through and just keep going.
  if (s_canvas && s_canvas->getBuffer() && audio_isPlaying()) return;

  // Detect transport-state changes so the icons repaint automatically.
  static int s_lastTransport = -1;
  int st = (int)currentTransport();
  if (st != s_lastTransport) { s_lastTransport = st; s_dirty = true; }

  if (s_dirty) {
    s_dirty = false;
    g.fillScreen(COL_BG);
    drawHeader();
    if (s_btMode) drawBtCard(); else drawStationCard();
    drawTransportIcons();
    flush();
  }
}
