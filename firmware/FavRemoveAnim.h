#pragma once
#include "StaffEffect.h"

class FavRemoveAnim : public StaffEffect {
public:
    FavRemoveAnim() {
        t_run = t_beat * 2;     // два одинаковых удара подряд
        // t_prepare, t_restore, t_margin — по умолчанию из StaffEffect
    }

protected:
    const unsigned long t_rise = 60;    // нарост: резкий, но не мгновенный
    const unsigned long t_beat = 350;   // один удар целиком (нарост + затухание)

    const uint8_t peak = 255;           // пик удара относительно цвета

    void processing(State &stateRef, CRGB* arr) override {
        unsigned long el = runElapsed();
        if (finishIfDone(stateRef, el)) return;

        uint8_t v = beatEnvelope(el % t_beat, t_rise, t_beat, peak);
        fillAll(arr, colorCherry, v);
    }
};
