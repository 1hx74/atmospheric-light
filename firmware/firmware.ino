#include <Arduino.h>
#include <FastLED.h>
#include "Input.h"
#include "EffectSequence.h"
#include "FSM.h"
#include "UI.h"
#include "ZigbeeInput.h"
#include "Brightness.h"

#define P_BUTTON 1
#define ENC_A_PIN  6
#define ENC_B_PIN  7
#define TOGGLE_PIN 4

#define OFF_POLL_MS 20          // период опроса кнопки при выключенной ленте

// тумблер: лимит тока БП 5 В (разомкнут — 3 А, на землю — 2 А)
#define LIMIT_HIGH_MA 3000
#define LIMIT_LOW_MA  2000
#define LED_CH_MA     20        // WS2812: 20 мА на канал
#define LED_DARK_MA   1
#define BOARD_MA      250       // ESP32-C6 с Zigbee, пики
#define BRIGHT_TAU_MS 250       // сглаживание level

#define NUM_LEDS 50
#define DATA_PIN 14

CRGB leds[NUM_LEDS];

InputState nowState;
Input input(&nowState, P_BUTTON, ENC_A_PIN, ENC_B_PIN);

// индексы: 0 Firefly, 1 Bulbs, 2 Wave, 3 Vintage, 4 Neo, 5 Aurora
// подборка: {эффект, value крутилки} — своё значение, не из избранного
const PackEntry newYearPack[] = {
    {3, 512},   // Vintage — ретро-гирлянда (value не влияет)
    {1, 323},   // Bulbs — красный/оранжевый, ~700 мс
    {5, 870},   // Aurora — золото
    {5, 512},   // Aurora — медь
    {2, 128},   // Wave — тёплый оранжевый
};
const PackEntry halloweenPack[] = {
    {5, 1023},  // Aurora — лава
    {2, 771},   // Wave — фиолетовый
    {5,  395},  // Aurora — слива
    {1, 753},   // Bulbs — красный/оранжевый, ~1500 мс
    {2, 128},   // Wave — оранжевый
};

EffectSequence effectSequence;
Effect* nowEffect = nullptr;

Favorites favorites;
uint8_t toShowUI[5];

FSM fsm(&nowState, effectSequence, nowEffect, leds, NUM_LEDS, toShowUI, favorites);

UI ui(leds, NUM_LEDS, toShowUI);

ZigbeeInput zigbee;
uint8_t gBrightness = 255;      // итоговая яркость для фейдов анимаций
uint8_t ceilingBrightness = 255;
uint8_t targetLevel = ZB_LEVEL_MAX;   // level хаба; после перезагрузки 100%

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
    FastLED.setBrightness(gBrightness);   // фейды UI могли оставить другую
    FastLED.clear(true);
  }
}

// потолок по тумблеру: вся лента белая на полную = лимит БП
void applyLimit() {
  uint32_t ma = digitalRead(TOGGLE_PIN) ? LIMIT_HIGH_MA : LIMIT_LOW_MA;
  uint32_t ledMa = ma > BOARD_MA + NUM_LEDS * LED_DARK_MA ? ma - BOARD_MA - NUM_LEDS * LED_DARK_MA : 0;
  ceilingBrightness = min<uint32_t>(255, 255UL * ledMa / (NUM_LEDS * 3 * LED_CH_MA));
}

void setup() {
  input.begin();
  favorites.begin(); 

  FastLED.addLeds<WS2812, DATA_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setDither(0);

  pinMode(TOGGLE_PIN, INPUT_PULLUP);
  applyLimit();
  gBrightness = ceilingBrightness;
  FastLED.setBrightness(gBrightness);

  zigbee.begin();   // не блокирует: стек в своей задаче
}


// слот цвета ряда 0 (макс. насыщенность) для эффекта из избранного; иначе нечего сообщать
static uint8_t colorSlot(int idx) {
  int k = 0;
  for (int i = 0; i < EFFECT_COUNT; i++) {
    if (!favorites.has(i)) continue;
    if (i == idx) return ZB_MODE_COLOR0 + k;
    k++;
  }
  return ZB_MODE_NONE;
}

void loop() {
  input.update();

  applyLimit();

  ZigbeeState zs;
  if (zigbee.take(zs)) {
    if (zs.onPending) applyPower(zs.on);
    if (zs.lightPending) targetLevel = zs.level;
    if (zs.modePending) {
      const PackEntry* p = zs.mode == ZB_MODE_NY ? newYearPack : zs.mode == ZB_MODE_HW ? halloweenPack : nullptr;
      uint8_t n = zs.mode == ZB_MODE_NY ? sizeof(newYearPack)/sizeof(newYearPack[0])
                : zs.mode == ZB_MODE_HW ? sizeof(halloweenPack)/sizeof(halloweenPack[0]) : 0;
      fsm.selectMode(zs.mode, p, n);
    }
  }

  // level сглаживаем по времени, яркость — квадрат от потолка, минимум 1
  static float level = ZB_LEVEL_MAX;
  static uint32_t lastMs = 0;
  uint32_t now = millis();
  float dt = min<uint32_t>(now - lastMs, 100);
  lastMs = now;
  if (!fsm.isOn() || fabsf(targetLevel - level) < 0.5f) level = targetLevel;
  else level += (targetLevel - level) * dt / (BRIGHT_TAU_MS + dt);
  float bright = max(1.0f, ceilingBrightness * level * level / (ZB_LEVEL_MAX * ZB_LEVEL_MAX));
  gBrightness = bright + 0.5f;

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
  uint8_t lm = fsm.takeLocalReport();
  if (lm == ZB_MODE_MANUAL) lm = colorSlot(effectSequence.index());
  if (lm != ZB_MODE_NONE) zigbee.reportLocalMode(lm);

  static uint8_t phase = 0;
  phase += 167;
  uint8_t whole = bright;
  FastLED.setBrightness(whole + ((bright - whole) * 256 > phase));
  ui.update();

  FastLED.show();
  delay(SHOW_DELAY_MS);
}
