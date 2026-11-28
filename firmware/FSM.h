#pragma once
#include <Arduino.h>
#include "Input.h"
#include "EffectSequence.h"
#include "Favorites.h"

#define DEMO_INTERVAL   30000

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
    void setPower(bool on);   // выкл: update() не рисует; вкл: эффект стартует заново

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

    void selectEffect(Effect* e);
    void toggleFavorite();
    bool selectNextFavorite();
};