#pragma once
#include "Effect.h"
#include <Arduino.h>
#include <FastLED.h>

/*
  StaffEffect — база для служебных анимаций (отклик интерфейса: загрузка,
  добавление/удаление из избранного, демо, ручной режим и т.п.).

  Жизненный цикл (конечный автомат):
    begin()  — сброс таймеров, state = START, затем onBegin() потомка.
    START    — prepare(): плавно гасим старую картинку за t_prepare,
               в конце чистим ленту и возвращаем полную яркость -> RUN.
    RUN      — processing(): рисует сам эффект потомок, пока не пройдёт t_run,
               затем ставит state = END.
    END      — restore(): плавно поднимаем яркость за t_restore.
               Из END эффект сам не выходит: FSM снимает его по getTime().

  Чтобы написать свою служебную анимацию, унаследуйся от этого класса:
    - в конструкторе задай t_run (и при желании t_prepare / t_restore / t_margin);
    - реализуй processing(): runElapsed() -> finishIfDone() -> рисование;
    - onBegin() — если нужно сбросить/посчитать что-то своё при старте;
    - prepare() можно переопределить, если не нужно стандартное затухание (см. LoadAnim).

  Яркость и dither во время эффекта меняет сам StaffEffect (FastLED.setBrightness /
  setDither), потомки трогают только массив leds.
*/

class StaffEffect : public Effect {
public:
    // Полная длительность эффекта (мс): затухание старого + сам эффект + проявление + запас.
    // Потомки НЕ переопределяют, а выставляют t_prepare / t_run / t_restore / t_margin в конструкторе.
    virtual unsigned long getTime() {
        return t_prepare + t_run + t_restore + t_margin;
    }

    // Старт эффекта: лента, её длина и яркость, к которой надо вернуться после фейдов
    void begin(CRGB* _leds, int _num_leds, uint8_t _maxBrightness) {
        leds = _leds;
        num_leds = _num_leds;
        maxBrightness = _maxBrightness;
        restoreStart = 0;
        prepareStart = 0;
        runStart = 0;
        state = START;
        onBegin();
    }

    // Вызывается каждый кадр; value (энкодер) служебным эффектам не нужен
    void update(uint16_t value) override {
        switch (state) {
            case START:
                prepare(state, leds);
                break;
            case RUN:
                processing(state, leds);
                // Эффект закончился в этом кадре и ничего не нарисовал: сразу ставим яркость
                // проявления, иначе один кадр основного эффекта вспыхнет на полной яркости.
                if (state == END) restore(state, leds);
                break;
            case END:
                restore(state, leds);
                break;
        }
    }

protected:
    CRGB* leds = nullptr;   // лента (задаётся в begin)
    int num_leds = 0;       // количество диодов

    enum State { START, RUN, END };
    State state = START;    // текущая фаза автомата

    // ---------- Единые цвета (80% от максимума: 255 * 0.8 = 204) ----------
    const CRGB colorWhite  = CRGB(204, 204, 204);
    const CRGB colorCherry = CRGB(204, 0, 5);      // вишнёвый, уже с учётом 80%

    // Dither вне фейдов: как в setup() прошивки (FastLED.setDither(0)).
    // На время fade in/out включаем BINARY_DITHER — без него на низкой яркости (особенно при
    // BRIGHTNESS2 = 10) яркость идёт ступеньками, а у тёплых цветов (оранжевый, жёлтый)
    // каналы квантуются по-разному и цвет «гуляет».
    static const uint8_t kIdleDither = DISABLE_DITHER;

    // ---------- Единые тайминги (мс) ----------
    unsigned long t_prepare = 200;   // затухание предыдущей картинки до старта эффекта
    unsigned long t_run     = 0;     // длительность самого эффекта (задаёт потомок)
    unsigned long t_restore = 200;   // плавное проявление после эффекта
    unsigned long t_margin  = 100;   // запас на дребезг таймеров

    // Моменты начала фаз (millis). 0 = «фаза ещё не началась», засекается в первом кадре фазы.
    unsigned long prepareStart = 0;
    unsigned long runStart     = 0;
    unsigned long restoreStart = 0;

    uint8_t maxBrightness = 255;     // яркость, которую выставил пользователь (тумблер)

    // Хук потомка: вызывается в конце begin(), когда leds/num_leds уже известны
    virtual void onBegin() {}

    // ---------- Время ----------

    // Ограничить value диапазоном [lo, hi] (своя версия, чтобы не зависеть от fl/clamp.h,
    // которого нет в новых версиях FastLED). Логика та же, что у fl::clamp.
    template <typename T>
    static T clamp(T value, T lo, T hi) {
        if (value < lo) return lo;
        if (value > hi) return hi;
        return value;
    }

    // Прогресс 0..1; нулевая длительность = сразу готово (без деления на 0)
    static float progress(unsigned long start, unsigned long duration) {
        if (duration == 0) return 1.0f;
        return clamp((float)(millis() - start) / duration, 0.0f, 1.0f);
    }

    // Сколько мс прошло с начала RUN. Первый вызов в фазе RUN засекает старт.
    unsigned long runElapsed() {
        unsigned long now = millis();
        if (runStart == 0) runStart = now;
        return now - runStart;
    }

    // Если эффект отработал t_run — переводит в END и возвращает true (рисовать не нужно)
    bool finishIfDone(State &stateRef, unsigned long elapsed) {
        if (elapsed >= t_run) {
            stateRef = END;
            return true;
        }
        return false;
    }

    // ---------- Яркость / цвет ----------

    // Глаз воспринимает яркость нелинейно: при линейном спаде огонёк «тухнет резко» в конце,
    // а при линейном росте «вспыхивает» в начале. Квадрат (gamma ~2) выравнивает ощущение.
    static float ease(float t) {
        return t * t;
    }

    // Доля 0..1 -> масштаб 0..255 для nscale8 (с отбрасыванием дробной части)
    static uint8_t toScale(float k) {
        return (uint8_t)(255 * k);
    }

    // Копия цвета, приглушённая до scale/256 (nscale8)
    static CRGB dimmed(CRGB color, uint8_t scale) {
        color.nscale8(scale);
        return color;
    }

    // То же с 16-битным масштабом (0..65535) и округлением — для плавных градиентов
    static CRGB dimmed16(CRGB color, uint16_t scale) {
        color.r = (uint8_t)(((uint32_t)color.r * scale + 32767) / 65535);
        color.g = (uint8_t)(((uint32_t)color.g * scale + 32767) / 65535);
        color.b = (uint8_t)(((uint32_t)color.b * scale + 32767) / 65535);
        return color;
    }

    // Залить всю ленту одним цветом
    void fillAll(CRGB* arr, const CRGB &color) {
        for (int i = 0; i < num_leds; i++) arr[i] = color;
    }

    // Залить всю ленту цветом, приглушённым до scale
    void fillAll(CRGB* arr, const CRGB &color, uint8_t scale) {
        fillAll(arr, dimmed(color, scale));
    }

    // Огибающая одного «удара сердца» (целочисленная), 0..peak.
    // t — время от начала удара, rise — длительность нароста, len — длительность удара целиком.
    // Нарост: ease-out (2x - x^2) — быстро стартует, мягко подходит к пику.
    // Спад: квадратичный — сначала быстро, потом мягко тает.
    static uint8_t beatEnvelope(unsigned long t, unsigned long rise, unsigned long len, uint8_t peak) {
        if (t >= len) return 0;

        uint32_t f;
        if (t < rise) {
            uint32_t x = t * 255 / rise;                  // 0..255
            f = x * (510 - x) / 255;                      // 2x - x^2, 0..255
        } else {
            uint32_t x = (len - t) * 255 / (len - rise);  // 255..0
            f = x * x / 255;
        }
        return (uint8_t)(peak * f / 255);
    }

    // Один шаг фейда яркости. startRef засекается в первом кадре.
    // fadeIn = false: maxBrightness -> 0, true: 0 -> maxBrightness (оба через ease).
    // На время фейда включён BINARY_DITHER; по окончании — полная яркость и kIdleDither.
    // Возвращает прогресс 0..1.
    float fadeStep(unsigned long &startRef, unsigned long duration, bool fadeIn) {
        if (startRef == 0) {
            startRef = millis();
        }
        float t = progress(startRef, duration);
        FastLED.setDither(BINARY_DITHER);
        FastLED.setBrightness((uint8_t)(maxBrightness * ease(fadeIn ? t : 1.0f - t)));

        if (t >= 1.0f) {
            FastLED.setBrightness(maxBrightness);
            FastLED.setDither(kIdleDither);
        }
        return t;
    }

    // ---------- Фазы ----------

    // START: затухание старой картинки, затем чистая лента и переход в RUN
    virtual void prepare(State &stateRef, CRGB* arr) {
        if (fadeStep(prepareStart, t_prepare, false) >= 1.0f) {
            // Чистим, чтобы старая картинка не мигнула при возврате яркости
            fill_solid(arr, num_leds, CRGB::Black);
            stateRef = RUN;
        }
    }

    // RUN: сам эффект. Обязателен у потомка; по окончании ставит stateRef = END
    virtual void processing(State &stateRef, CRGB* arr) = 0;

    // END: плавное проявление картинки после эффекта
    void restore(State &stateRef, CRGB* arr) {
        fadeStep(restoreStart, t_restore, true);
    }
};
