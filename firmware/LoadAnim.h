#pragma once
#include <Arduino.h>
#include <FastLED.h>
#include "StaffEffect.h"

class LoadAnim : public StaffEffect {
public:
    LoadAnim() {
        t_prepare = 0;      // prepare мгновенный
        t_run     = 0;      // RUN не используется
        t_restore = 1800;   // длительность плавного появления
    }

protected:
    // Старт: сразу в темноту и переходим к плавному подъёму яркости
    void prepare(State &stateRef, CRGB* arr) override {
        FastLED.setBrightness(0);
        stateRef = END;
    }

    // В RUN мы никогда не попадаем, но метод чисто виртуальный
    void processing(State &stateRef, CRGB* arr) override {
        stateRef = END;
    }
};