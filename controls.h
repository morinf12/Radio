#pragma once
#include <Arduino.h>

// Four-button input. Pins are active-LOW with internal pull-ups.
enum CtrlEvent {
  CTRL_NONE = 0,
  CTRL_PREV,           // LEFT  -> previous channel
  CTRL_NEXT,           // RIGHT -> next channel
  CTRL_PLAY_PAUSE,     // ROUND -> play / pause
  CTRL_STOP,           // STOP  -> stop playback (disconnect)
};

void       controls_begin();
CtrlEvent  controls_poll();          // returns next event or CTRL_NONE
void       controls_inject(CtrlEvent ev); // queue a simulated event (web debug)
