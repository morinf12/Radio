#include "mode.h"
#include <Preferences.h>

static RunMode s_mode = MODE_RADIO;

RunMode mode_load() {
  Preferences p;
  uint8_t v = MODE_RADIO;
  if (p.begin("radio", true)) {
    v = p.getUChar("mode", MODE_RADIO);
    p.end();
  }
  s_mode = (v == MODE_BLUETOOTH) ? MODE_BLUETOOTH : MODE_RADIO;
  return s_mode;
}

RunMode mode_get() { return s_mode; }

void mode_save(RunMode m) {
  s_mode = m;
  Preferences p;
  if (p.begin("radio", false)) {
    p.putUChar("mode", (uint8_t)m);
    p.end();
  }
}

void mode_switchTo(RunMode m) {
  Serial.printf("[Mode] switching to %s, rebooting\n", mode_name(m));
  mode_save(m);
  delay(200);
  ESP.restart();
  for (;;) delay(1000);
}

const char* mode_name(RunMode m) {
  return m == MODE_BLUETOOTH ? "bluetooth" : "radio";
}
