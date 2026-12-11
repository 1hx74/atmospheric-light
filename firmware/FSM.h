#pragma once
#include <Arduino.h>
#include "Input.h"
#include "EffectSequence.h"
#include "Favorites.h"
#include "ZigbeeInput.h"

#define DEMO_INTERVAL   30000

struct PackEntry { int idx; uint16_t value; };   // элемент подборки: эффект и его value

enum FSMState {
    LOAD,
    FAVORITE,
    MANUAL,
    DEMO
};

class FSM {
public:
    FSM(InputState* state, EffectSequence& seq, Effect*& currentEffect,
        CRGB* leds, uint16_t numLeds, uint8_t* toShowUI, Favorites& favorites);

    void update();
    FSMState getState() const;
    void setState(FSMState newState);
    bool isOn() const;
    void selectMode(uint8_t mode, const PackEntry* pack = nullptr, uint8_t packLen = 0);   // режим от хаба (ZB_MODE_*)
    void setPower(bool on);   // выкл: update() не рисует; вкл: эффект стартует заново
    uint8_t takeLocalReport();   // режим для отчёта хабу после кнопки, иначе ZB_MODE_NONE

private:
    FSMState fsmState;
    bool powered = true;

    InputState* state;
    EffectSequence& effectSequence;
    Effect*& nowEffect;
    CRGB* leds;
    uint16_t numLeds;
    uint8_t* toShowUI;
    Favorites& favorites;

    unsigned long demoLastSwitch = 0;
    uint16_t value = EFFECT_DEFAULT_VALUE;
    const PackEntry* pack = nullptr;   // nullptr — избранное, иначе подборка
    uint8_t packLen = 0;
    uint8_t packAt = 0;              // текущий элемент подборки
    uint8_t localReport = ZB_MODE_NONE;

    void selectEffect(Effect* e, int v = -1);   // v >= 0 — value подборки, иначе избранное / 512
    void toggleFavorite();
    bool selectPackAt(uint8_t i);
    bool selectNextFavorite();
};