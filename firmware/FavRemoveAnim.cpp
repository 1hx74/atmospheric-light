#pragma once
#include "StaffEffect.h"

class FavRemoveAnim : public StaffEffect {
public:
    unsigned long getTime() override {
        return t_run + t_prepare + t_restore + 100;
    }

protected:
    const unsigned long t_run = 500;
    unsigned long start = 0;

    void onBegin() override { start = 0; }

    void processing(State &stateRef, CRGB* arr) override {
        if (start == 0) start = millis();
        if (millis() - start >= t_run) {
            stateRef = END;
            return;
        }
        for (int i = 0; i < num_leds; i++) arr[i] = CRGB::Blue;
    }
};