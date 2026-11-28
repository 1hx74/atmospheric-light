#include <Arduino.h>
#include <FastLED.h>
#include "Input.h"
#include "EffectSequence.h"
#include "FSM.h"
#include "UI.h"

#define BRIGHTNESS 200
#define BRIGHTNESS2 10

#define P_BUTTON 1
#define ENC_A_PIN  6
#define ENC_B_PIN  7
#define TOGGLE_PIN 4

#define NUM_LEDS 50
#define DATA_PIN 14

CRGB leds[NUM_LEDS];

InputState nowState;
Input input(&nowState, P_BUTTON, ENC_A_PIN, ENC_B_PIN);

EffectSequence effectSequence;
Effect* nowEffect = nullptr;

Favorites favorites;
uint8_t toShowUI[5];

FSM fsm(&nowState, effectSequence, nowEffect, leds, NUM_LEDS, toShowUI, favorites);

UI ui(leds, NUM_LEDS, toShowUI);

constexpr uint32_t SHOW_DELAY_MS = (NUM_LEDS * 30UL + 300) / 1000 + 1;

void setup() {
  input.begin();
  favorites.begin(); 

  FastLED.addLeds<WS2812, DATA_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setDither(0);
  

  pinMode(TOGGLE_PIN, INPUT_PULLUP);
  bool x = digitalRead(TOGGLE_PIN);
  if (x) {FastLED.setBrightness(BRIGHTNESS);}
  else {FastLED.setBrightness(BRIGHTNESS2);}
}


void loop() {
  input.update();

  fsm.update();

  ui.update();
  
  FastLED.show();
  delay(SHOW_DELAY_MS);
}
