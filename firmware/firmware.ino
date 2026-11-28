#include <Arduino.h>
#include <FastLED.h>
#include "Input.h"
#include "EffectSequence.h"
#include "FSM.h"
#include "UI.h"
#include "ZigbeeInput.h"

#define BRIGHTNESS 200
#define BRIGHTNESS2 10

#define P_BUTTON 1
#define ENC_A_PIN  6
#define ENC_B_PIN  7
#define TOGGLE_PIN 4

#define OFF_POLL_MS 20          // период опроса кнопки при выключенной ленте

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

ZigbeeInput zigbee;
uint8_t baseBrightness = BRIGHTNESS;

constexpr uint32_t SHOW_DELAY_MS = (NUM_LEDS * 30UL + 300) / 1000 + 1;

// вкл/выкл ленты; выкл — один чёрный кадр, дальше рендера нет
void applyPower(bool on) {
  if (on == fsm.isOn()) return;
  fsm.setPower(on);
  if (on) {
    toShowUI[static_cast<int>(UIAnimation::LOAD_EFFECT)] += 1;   // плавное появление
    ui.update();   // старт LoadAnim до первого кадра эффекта
  } else {
    ui.reset();
    FastLED.setDither(0);
    FastLED.setBrightness(baseBrightness);   // фейды UI могли оставить другую
    FastLED.clear(true);
  }
}

void setup() {
  input.begin();
  favorites.begin(); 

  FastLED.addLeds<WS2812, DATA_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setDither(0);
  

  pinMode(TOGGLE_PIN, INPUT_PULLUP);
  bool x = digitalRead(TOGGLE_PIN);
  baseBrightness = x ? BRIGHTNESS : BRIGHTNESS2;
  FastLED.setBrightness(baseBrightness);

  zigbee.begin();   // не блокирует: стек в своей задаче
}


void loop() {
  input.update();

  ZigbeeState zs;
  if (zigbee.take(zs) && zs.onPending) applyPower(zs.on);

  if (!fsm.isOn()) {
    if (!nowState.buttonClick) {
      delay(OFF_POLL_MS);   // лента чёрная, ничего не рисуем и не шлём
      return;
    }
    nowState = {};          // клик только будит, эффект им не переключается
    applyPower(true);
    zigbee.setLocalOn(true);
  }

  fsm.update();

  ui.update();
  
  FastLED.show();
  delay(SHOW_DELAY_MS);
}
