#pragma once
#include <Arduino.h>
#include <FastLED.h>
#include "StaffEffect.h"

/*
  ManualAnim — бегущий след через всю ленту (отклик на переход в ручной режим).

  Что сделано ради плавности:
  - Профиль следа непрерывный: мягкий нарост за headLen диодов (smoothstep) и
    затухание за trailLength диодов по квадрату (как ease() в StaffEffect — глаз
    воспринимает такой спад равномерным). Резкой границы «полная яркость -> чёрный»
    больше нет, поэтому за кадр яркость диода меняется на несколько единиц, а не на 204.
  - Позиция дробная (субпиксельное движение): профиль считается в центре каждого
    диода, так что след «перетекает» между диодами, а не прыгает.
  - Время для позиции берётся из micros(): кадр ~3-4 мс, и шаг millis() в 1 мс
    давал бы заметную неравномерность движения. Конец эффекта — по-прежнему t_run.
  - Яркость считается во float и переводится в 8 бит с округлением в самом конце (dimmed16).
  - На время бега включён BINARY_DITHER: при BRIGHTNESS2 = 10 у белого всего ~8
    реальных уровней, без dither хвост гаснет ступеньками. Возврат к kIdleDither
    делает restore() в конце проявления (как и после остальных фейдов).
  - Скорость постоянная: след въезжает из-за края и уезжает за край, так что старт и
    стоп не видны, а ease-in-out только увеличил бы скорость (и скачки) в середине.
*/

class ManualAnim : public StaffEffect {
private:
    float trailLength = 2;          // длина затухающего хвоста, диодов
    float headLen = 0;              // длина мягкого нароста перед ярким краем, диодов
    unsigned long runStartUs = 0;   // старт бега в micros (для дробной позиции)
    bool runStarted = false;

public:
    ManualAnim() {
        t_prepare = 400;    // плавный вход: затухание предыдущей картинки (базовый prepare)
        t_run     = 1200;    // сам эффект
        t_restore = 600;    // плавный выход
    }

protected:
    // smoothstep: 0..1 -> 0..1 с нулевой скоростью на концах
    static float smooth(float x) {
        x = clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    // Яркость следа (0..1) на расстоянии d диодов от яркого края.
    // d < 0 — нарост (headLen диодов), d >= 0 — хвост (trailLength диодов).
    float profile(float d) const {
        if (d < 0) return smooth(1.0f + d / headLen);
        if (d >= trailLength) return 0.0f;
        float s = 1.0f - d / trailLength;
        return s * s;
    }

    void processing(State &stateRef, CRGB* arr) override {
        unsigned long elapsed = runElapsed();
        if (!runStarted) {
            runStarted = true;
            runStartUs = micros();
        }
        if (finishIfDone(stateRef, elapsed)) return;

        FastLED.setDither(BINARY_DITHER);

        float t = clamp((float)(micros() - runStartUs) / (t_run * 1000.0f), 0.0f, 1.0f);

        // Путь: от «весь след за левым краем» до «весь след за правым краем»,
        // так что в первом и последнем кадре все диоды чёрные.
        float from = -trailLength;
        float to   = num_leds + headLen;
        float pos  = from + t * (to - from);

        for (int i = 0; i < num_leds + trailLength; i++) {
            float k = profile(i - pos);
            if (num_leds - 1 - i >= 0){
            arr[num_leds - 1 - i] = dimmed16(colorWhite, (uint16_t)(k * 65535.0f + 0.5f));}
        }
    }

    void onBegin() override {
        trailLength = num_leds / 4;                     // как было: четверть ленты
        if (trailLength < 1) trailLength = 1;
        headLen = trailLength / 3;                      // 4 диода при 50
        if (headLen < 1) headLen = 1;
        runStarted = false;
    }
};
