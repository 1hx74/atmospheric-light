#pragma once
#include "StaffEffect.h"

class DemoAnim : public StaffEffect {
public:
    DemoAnim() {
        t_prepare = 200;    // плавный вход: затухание предыдущей картинки (базовый prepare)
        t_run     = t_segment * segments;   // сам эффект: 1000 мс (как было)
        t_restore = 400;    // плавный выход
        t_margin  = 600;    // увеличенный запас для демо (как было)
    }

protected:
    static const int segments = 5;

    const unsigned long t_segment = 200;
    const unsigned long t_fade = 300;   // затухание сегмента: дольше t_segment, поэтому предыдущий
                                        // сегмент ещё 100 мс догорает, пока горит следующий

    // Яркость (0..1) сегмента, который горит уже segElapsed мс
    float segFade(unsigned long segElapsed) {
        float t = (float)segElapsed / t_fade;
        t = clamp(t, 0.0f, 1.0f);
        return 1.0f - t;
    }

    void processing(State &stateRef, CRGB* arr) override {
        unsigned long elapsed = runElapsed();

        if (finishIfDone(stateRef, elapsed)) return;

        int activeSeg = elapsed / t_segment;
        unsigned long segElapsed = elapsed % t_segment;

        fillAll(arr, CRGB::Black);

        for (int seg = 0; seg < segments; seg++) {
            float k = 0.0f;     // 0..1 — доля от colorWhite

            if (seg == activeSeg) {
                k = segFade(segElapsed);
            }
            else if (seg == activeSeg - 1) {
                k = segFade(segElapsed + t_segment);   // предыдущий сегмент догорает
            }

            CRGB c = dimmed(colorWhite, toScale(k));

            // Границы сегмента: лента делится на segments частей при любой длине,
            // остаток диодов распределяется по сегментам (при 50 диодах — ровно по 10).
            int from = seg * num_leds / segments;
            int to   = (seg + 1) * num_leds / segments;
            for (int idx = from; idx < to; idx++) {
                arr[idx] = c;
            }
        }
    }
};
