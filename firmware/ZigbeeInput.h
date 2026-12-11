#pragma once
#include <Arduino.h>

// Окно сопряжения от включения питания, мс; не сопряжены за это время — Zigbee выключается до перезагрузки
// Чтобы забыть сеть: перепрошей с Tools -> Erase All Flash Before Sketch Upload: Enabled
#define ZB_PAIR_TIMEOUT_MS 120000UL

#define ZB_LEVEL_MAX 254   // 100% в Zigbee (библиотека по умолчанию ставит 255)
#define ZB_LEVEL_MIN 2     // level 0..1 приходит при Off, это не яркость: игнорируем (1% Алисы = 3)

// Режим от хаба: 0 избранное, 1 демо, 2 новый год, 3 хеллоуин, 4..21 слот цвета = ряд*6 + оттенок (ряд 0 макс, 1 сред, 2 мин)
#define ZB_MODE_FAV    0
#define ZB_MODE_DEMO   1
#define ZB_MODE_NY     2
#define ZB_MODE_HW     3
#define ZB_MODE_COLOR0 4
#define ZB_MODE_MANUAL 0xFE  // локальный ручной: слот цвета посчитает firmware
#define ZB_MODE_NONE   0xFF

// Состояние, которое пишут колбэки Zigbee (читать только через take())
struct ZigbeeState {
    bool on;
    uint8_t level;          // 0..255, уровень яркости
    uint8_t r, g, b;        // пока не используется
    bool onPending;         // on изменился командой хаба
    bool lightPending;      // level/rgb изменились командой хаба
    uint8_t mode;           // последний режим, выбранный цветом/температурой
    bool modePending;       // mode изменился командой хаба
};

class ZigbeeInput {
public:
    // Не блокирует: весь Zigbee живёт в своей задаче
    void begin();

    // Забирает команды хаба; true, если что-то пришло. Только из loop()
    bool take(ZigbeeState& out);

    // Локальное включение/выключение (кнопка): запоминаем и сообщаем хабу
    void setLocalOn(bool on);

    // Сообщить хабу локально выбранный режим (ZB_MODE_*), без смены on/level
    void reportLocalMode(uint8_t mode);
};
