#include "controls.h"
#include "config.h"

// Four-button input (Left/Right/Round/Stop). Pins are active-LOW with
// internal pull-ups.
//
// Mapping:
//   LEFT  -> CTRL_PREV         (previous channel / previous track)
//   RIGHT -> CTRL_NEXT         (next channel / next track)
//   ROUND -> CTRL_PLAY_PAUSE   (play / pause)
//   STOP  short press -> CTRL_STOP  (stop / disconnect), fired on release
//   STOP  long press  -> CTRL_MODE  (switch Radio <-> Bluetooth), fired once
//                                    after STOP_LONG_MS while still held
//   STOP + ROUND  -> CTRL_COMBO  (Bluetooth: disconnect the phone). Press STOP
//                    first, then ROUND while STOP is still down (before the
//                    2 s mode switch), and keep both held COMBO_MS. Pressing
//                    STOP first means no single-button event fires on the way
//                    in, and nothing fires when the combo is released.
//
// LEFT/RIGHT/ROUND fire immediately on press. No auto-repeat.

static const uint8_t   s_pins[]   = {
  BTN_LEFT_PIN, BTN_RIGHT_PIN, BTN_ROUND_PIN, BTN_STOP_PIN
};
static const CtrlEvent s_events[] = {
  CTRL_PREV, CTRL_NEXT, CTRL_PLAY_PAUSE, CTRL_STOP
};
static const uint8_t NUM_BTNS = sizeof(s_pins) / sizeof(s_pins[0]);
static const uint8_t STOP_IDX = 3;

static const uint32_t DEBOUNCE_MS  = 50;
static const uint32_t STOP_LONG_MS = 2000;
static const uint32_t COMBO_MS     = 3000;
static const uint8_t  ROUND_IDX    = 2;

static int8_t   s_heldIdx        = -1;
static uint32_t s_pressStart     = 0;
static bool     s_longFired      = false;
static bool     s_ignoreRelease  = false;  // button was held at boot
static bool     s_stopHeldAtBoot = false;
static bool     s_combo          = false;  // STOP + ROUND both pressed
static uint32_t s_comboStart     = 0;
static bool     s_comboFired     = false;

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

    if (s_heldIdx == STOP_IDX && !s_ignoreRelease) {
      bool roundDown = digitalRead(s_pins[ROUND_IDX]) == LOW;

      // STOP + ROUND combo in progress.
      if (s_combo) {
        if (down && roundDown) {
          if (!s_comboFired && millis() - s_comboStart >= COMBO_MS) {
            s_comboFired = true;
            return CTRL_COMBO;
          }
          return CTRL_NONE;
        }
        // One button let go: wait until BOTH are up, then swallow the
        // release so it doesn't turn into a STOP or ROUND press.
        if (down || roundDown) return CTRL_NONE;
        delay(DEBOUNCE_MS);
        s_combo   = false;
        s_heldIdx = -1;
        return CTRL_NONE;
      }

      // ROUND joined STOP before the 2 s long press fired: start the combo.
      if (down && roundDown && !s_longFired) {
        s_combo      = true;
        s_comboFired = false;
        s_comboStart = millis();
        return CTRL_NONE;
      }

      if (down) {
        if (!s_longFired && millis() - s_pressStart >= STOP_LONG_MS) {
          s_longFired = true;
          return CTRL_MODE;
        }
        return CTRL_NONE;
      }
      // Released.
      s_heldIdx = -1;
      return s_longFired ? CTRL_NONE : CTRL_STOP;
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
        // STOP is decided on release (short) or after STOP_LONG_MS (long).
        if (i == STOP_IDX) return CTRL_NONE;
        return s_events[i];
      }
    }
  }
  return CTRL_NONE;
}
