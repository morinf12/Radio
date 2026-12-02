#include "controls.h"
#include "config.h"

// Four-button input (Left/Right/Round/Stop). Pins are active-LOW with
// internal pull-ups.
//
// Mapping:
//   LEFT  -> CTRL_PREV         (previous channel / previous track)
//   RIGHT -> CTRL_NEXT         (next channel / next track)
//   ROUND short press -> CTRL_PLAY_PAUSE (play / pause), fired on release
//   ROUND long press  -> CTRL_PLAY_LONG  (one-track mode), after 1 s held
//   STOP  short press -> CTRL_STOP       (stop), fired on release
//   STOP  long press  -> CTRL_MODE       (switch Radio <-> Bluetooth), after 2 s
//
// LEFT/RIGHT fire immediately on press. Buttons with a long-press action fire
// their short event on release instead. No auto-repeat.

static const uint8_t   s_pins[]   = {
  BTN_LEFT_PIN, BTN_RIGHT_PIN, BTN_ROUND_PIN, BTN_STOP_PIN
};
static const CtrlEvent s_events[] = {
  CTRL_PREV, CTRL_NEXT, CTRL_PLAY_PAUSE, CTRL_STOP
};
static const uint8_t NUM_BTNS = sizeof(s_pins) / sizeof(s_pins[0]);
static const uint8_t STOP_IDX = 3;
// Long-press duration (0 = no long press) and event, per button.
static const uint32_t  s_longMs[]  = { 0, 0, 1000, 2000 };
static const CtrlEvent s_longEv[]  = { CTRL_NONE, CTRL_NONE, CTRL_PLAY_LONG, CTRL_MODE };

static const uint32_t DEBOUNCE_MS  = 50;

static int8_t   s_heldIdx        = -1;
static uint32_t s_pressStart     = 0;
static bool     s_longFired      = false;
static bool     s_ignoreRelease  = false;  // button was held at boot
static bool     s_stopHeldAtBoot = false;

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
  delay(5);   // let the pull-ups settle before sampling
  if (digitalRead(BTN_STOP_PIN) == LOW) {
    // STOP held while powering up = "rescue" request (force radio mode).
    // Swallow this press so its release doesn't also fire CTRL_STOP.
    s_stopHeldAtBoot = true;
    s_heldIdx        = STOP_IDX;
    s_ignoreRelease  = true;
  }
}

bool controls_stopHeldAtBoot() { return s_stopHeldAtBoot; }

CtrlEvent controls_poll() {
  // Web-injected events take priority so the debug page feels responsive.
  CtrlEvent inj = injectPop();
  if (inj != CTRL_NONE) return inj;

  if (s_heldIdx >= 0) {
    bool down = digitalRead(s_pins[s_heldIdx]) == LOW;

    if (s_longMs[s_heldIdx] && !s_ignoreRelease) {
      if (down) {
        if (!s_longFired && millis() - s_pressStart >= s_longMs[s_heldIdx]) {
          s_longFired = true;
          return s_longEv[s_heldIdx];
        }
        return CTRL_NONE;
      }
      // Released.
      uint8_t idx = (uint8_t)s_heldIdx;
      s_heldIdx = -1;
      return s_longFired ? CTRL_NONE : s_events[idx];
    }

    // Other buttons (or a press held since boot): wait for release.
    if (down) return CTRL_NONE;
    s_heldIdx = -1;
    s_ignoreRelease = false;
  }

  // Scan for a new press.
  for (uint8_t i = 0; i < NUM_BTNS; i++) {
    if (digitalRead(s_pins[i]) == LOW) {
      delay(DEBOUNCE_MS);
      if (digitalRead(s_pins[i]) == LOW) {
        s_heldIdx   = i;
        s_pressStart = millis();
        s_longFired = false;
        // Buttons with a long press are decided on release or after the delay.
        if (s_longMs[i]) return CTRL_NONE;
        return s_events[i];
      }
    }
  }
  return CTRL_NONE;
}
