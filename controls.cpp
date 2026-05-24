#include "controls.h"
#include "config.h"

// Four-button input (Left/Right/Round/Stop). Pins are active-LOW with
// internal pull-ups.
//
// Mapping:
//   LEFT  -> CTRL_PREV         (previous channel)
//   RIGHT -> CTRL_NEXT         (next channel)
//   ROUND -> CTRL_PLAY_PAUSE   (play / pause)
//   STOP  -> CTRL_STOP         (stop / disconnect)
//
// Each press fires exactly one event - no auto-repeat (volume is web-UI only).

static const uint8_t   s_pins[]   = {
  BTN_LEFT_PIN, BTN_RIGHT_PIN, BTN_ROUND_PIN, BTN_STOP_PIN
};
static const CtrlEvent s_events[] = {
  CTRL_PREV, CTRL_NEXT, CTRL_PLAY_PAUSE, CTRL_STOP
};
static const uint8_t NUM_BTNS = sizeof(s_pins) / sizeof(s_pins[0]);

static const uint32_t DEBOUNCE_MS = 50;

static int8_t s_heldIdx = -1;

// Simulated events injected from the web debug page. Tiny FIFO so several
// rapid clicks are not dropped between poll() calls.
static const uint8_t INJECT_CAP = 8;
static volatile CtrlEvent s_inject[INJECT_CAP];
static volatile uint8_t   s_injHead = 0;
static volatile uint8_t   s_injTail = 0;

void controls_inject(CtrlEvent ev) {
  if (ev == CTRL_NONE) return;
  uint8_t next = (uint8_t)((s_injTail + 1) % INJECT_CAP);
  if (next == s_injHead) return;        // queue full, drop
  s_inject[s_injTail] = ev;
  s_injTail = next;
}

static CtrlEvent injectPop() {
  if (s_injHead == s_injTail) return CTRL_NONE;
  CtrlEvent ev = s_inject[s_injHead];
  s_injHead = (uint8_t)((s_injHead + 1) % INJECT_CAP);
  return ev;
}

void controls_begin() {
  for (uint8_t i = 0; i < NUM_BTNS; i++) {
    pinMode(s_pins[i], INPUT_PULLUP);
  }
}

CtrlEvent controls_poll() {
  // Web-injected events take priority so the debug page feels responsive.
  CtrlEvent inj = injectPop();
  if (inj != CTRL_NONE) return inj;

  // Held button: wait for release. No auto-repeat - each press fires once.
  if (s_heldIdx >= 0) {
    if (digitalRead(s_pins[s_heldIdx]) == LOW) return CTRL_NONE;
    s_heldIdx = -1;
  }

  // Scan for a new press.
  for (uint8_t i = 0; i < NUM_BTNS; i++) {
    if (digitalRead(s_pins[i]) == LOW) {
      delay(DEBOUNCE_MS);
      if (digitalRead(s_pins[i]) == LOW) {
        s_heldIdx = i;
        return s_events[i];
      }
    }
  }
  return CTRL_NONE;
}
