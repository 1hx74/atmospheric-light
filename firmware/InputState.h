#pragma once
#include <Arduino.h>

struct InputState {
  int16_t encoderDelta;

  bool buttonPressed;
  bool buttonClick;
  bool buttonDoubleClick;
  bool buttonTripleClick;
  bool buttonLongPress;
};
