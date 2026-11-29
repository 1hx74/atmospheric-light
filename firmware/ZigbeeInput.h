#pragma once
#include <Arduino.h>

// Окно сопряжения от включения питания, мс; не сопряжены за это время — Zigbee выключается до перезагрузки
// Чтобы забыть сеть: перепрошей с Tools -> Erase All Flash Before Sketch Upload: Enabled
#define ZB_PAIR_TIMEOUT_MS 120000UL

#define ZB_LEVEL_MAX 254   // 100% в Zigbee (библиотека по умолчанию ставит 255)
#define ZB_LEVEL_MIN 2     // level 0..1 приходит при Off, это не яркость: игнорируем (1% Алисы = 3)

// Состояние, которое пишут колбэки Zigbee (читать только через take())
struct ZigbeeState {
    bool on;
    uint8_t level;          // 0..255, уровень яркости
    uint8_t r, g, b;        // пока не используется
    bool onPending;         // on изменился командой хаба
    bool lightPending;      // level/rgb изменились командой хаба
};

class ZigbeeInput {
public:
    // Не блокирует: весь Zigbee живёт в своей задаче
    void begin();

    // Забирает команды хаба; true, если что-то пришло. Только из loop()
    bool take(ZigbeeState& out);

    // Локальное включение/выключение (кнопка): запоминаем и сообщаем хабу
    void setLocalOn(bool on);
};
