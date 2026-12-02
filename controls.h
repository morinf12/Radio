#pragma once
#include <Arduino.h>

// Four-button input. Pins are active-LOW with internal pull-ups.
enum CtrlEvent {
  CTRL_NONE = 0,
  CTRL_PREV,           // LEFT  -> previous channel
  CTRL_NEXT,           // RIGHT -> next channel
  CTRL_PLAY_PAUSE,     // ROUND -> play / pause
  CTRL_STOP,           // STOP  short press -> stop playback (disconnect)
  CTRL_MODE,           // STOP  long press (2 s) -> switch Radio <-> Bluetooth
  CTRL_PLAY_LONG,      // ROUND long press (1 s) -> Bluetooth: one-track mode on/off
};

void       controls_begin();
bool       controls_stopHeldAtBoot();   // STOP was held at power-up (rescue)
CtrlEvent  controls_poll();          // returns next event or CTRL_NONE
void       controls_inject(CtrlEvent ev); // queue a simulated event (web debug)
