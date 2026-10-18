#include <Arduino.h>
#include <FastLED.h>
#include "Input.h"
#include "EffectSequence.h"
#include "FSM.h"
#include "UI.h"

#define BRIGHTNESS 200

#define P_BUTTON 0
#define P_KNOB   A2

#define NUM_LEDS 50
#define DATA_PIN 1

CRGB leds[NUM_LEDS];

InputState nowState;
Input input(&nowState, P_BUTTON, P_KNOB);

EffectSequence effectSequence;
Effect* nowEffect = nullptr;

uint8_t toShowUI[ANIM_COUNT] = {0};

FSM fsm(&nowState, effectSequence, nowEffect, leds, NUM_LEDS, toShowUI);

UI ui(leds, NUM_LEDS, toShowUI);

constexpr uint32_t SHOW_DELAY_MS = (NUM_LEDS * 30UL + 300) / 1000 + 1;

void setup() {
  input.begin();

  FastLED.addLeds<WS2812, DATA_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setDither(0);
  FastLED.setBrightness(BRIGHTNESS);
}


void loop() {
  input.update();

  fsm.update();

  ui.update();
  
  FastLED.show();
  delay(SHOW_DELAY_MS);
}
