#include "ZigbeeInput.h"

#if defined(ZIGBEE_MODE_ZCZR)

#include "Zigbee.h"
#include "esp_ieee802154.h"

#define ZB_ENDPOINT 10
#define ZB_START_DELAY_MS 3000   // стек стартует после фейда загрузки, чтобы не рвать кадры

static ZigbeeColorDimmableLight zbLight(ZB_ENDPOINT);
static portMUX_TYPE zbMux = portMUX_INITIALIZER_UNLOCKED;
static ZigbeeState shared = {true, 255, 255, 255, 255, false, false};  // старт: включено
static bool reportPending = true;       // первый отчёт хабу после старта
static TaskHandle_t zbTask = nullptr;

// Запись команды хаба в shared: только копируем и выходим, FastLED не трогаем
static void store(bool on, uint8_t level, uint8_t r, uint8_t g, uint8_t b) {
    // эхо нашего же отчёта (вызов из zbTask) игнорируем
    if (xTaskGetCurrentTaskHandle() == zbTask) return;
    portENTER_CRITICAL(&zbMux);
    if (on != shared.on) {
        shared.on = on;
        shared.onPending = true;
    }
    if (level != shared.level || r != shared.r || g != shared.g || b != shared.b) {
        shared.level = level;
        shared.r = r; shared.g = g; shared.b = b;
        shared.lightPending = true;
    }
    portEXIT_CRITICAL(&zbMux);
}

// XY -> RGB (матрица sRGB + гамма) уже посчитала библиотека
static void onRgb(bool on, uint8_t r, uint8_t g, uint8_t b, uint8_t level) {
    store(on, level, r, g, b);
}

// миреды -> кельвины -> RGB (аппроксимация Tanner Helland)
static void onTemp(bool on, uint8_t level, uint16_t mireds) {
    float t = 10000.0f / max<uint16_t>(mireds, 1);   // кельвины / 100
    float r = t <= 66 ? 255 : 329.698727f * powf(t - 60, -0.1332048f);
    float g = t <= 66 ? 99.470802f * logf(t) - 161.119568f : 288.122170f * powf(t - 60, -0.0755148f);
    float b = t >= 66 ? 255 : t <= 19 ? 0 : 138.517731f * logf(t - 10) - 305.044793f;
    store(on, level, constrain((int)r, 0, 255), constrain((int)g, 0, 255), constrain((int)b, 0, 255));
}

// Радио в сон до перезагрузки
static void radioOff() {
    Zigbee.stop();
    esp_ieee802154_sleep();
}

static void zbRun(void*) {
    vTaskDelay(pdMS_TO_TICKS(ZB_START_DELAY_MS));
    zbLight.setManufacturerAndModel("Atmospheric", "TreeLight");
    zbLight.setPowerSource(ZB_POWER_SOURCE_MAINS);
    // XY + цветовая температура (0x0018): с одним XY Алиса цвет не показывает
    zbLight.setLightColorCapabilities(ZIGBEE_COLOR_CAPABILITY_X_Y | ZIGBEE_COLOR_CAPABILITY_COLOR_TEMP);
    zbLight.setLightColorTemperatureRange(153, 500);   // миреды: 6500K..2000K
    zbLight.onLightChangeRgb(onRgb);
    zbLight.onLightChangeTemp(onTemp);
    Zigbee.addEndpoint(&zbLight);

    // router: питание от USB, ретранслирует сеть и всегда слушает эфир
    if (!Zigbee.begin(ZIGBEE_ROUTER)) vTaskDelete(nullptr);

    // сеть в NVS есть — просто подключаемся, иначе ищем её в окне сопряжения
    esp_zb_lock_acquire(portMAX_DELAY);
    bool pairing = esp_zb_bdb_is_factory_new();
    esp_zb_lock_release();

    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));

        if (pairing) {
            if (Zigbee.connected()) {
                pairing = false;
            } else if (millis() >= ZB_PAIR_TIMEOUT_MS) {
                radioOff();
                vTaskDelete(nullptr);
            }
        }

        // отчёт хабу из этой же задачи, чтобы loop() не ждал блокировку стека
        bool rep;
        bool on;
        portENTER_CRITICAL(&zbMux);
        rep = reportPending;
        reportPending = false;
        on = shared.on;
        portEXIT_CRITICAL(&zbMux);
        if (rep) zbLight.setLightState(on);
    }
}

void ZigbeeInput::begin() {
    xTaskCreate(zbRun, "ZbInput", 6144, nullptr, 2, &zbTask);
}

bool ZigbeeInput::take(ZigbeeState& out) {
    portENTER_CRITICAL(&zbMux);
    out = shared;
    bool any = shared.onPending || shared.lightPending;
    shared.onPending = false;
    shared.lightPending = false;
    portEXIT_CRITICAL(&zbMux);
    return any;
}

void ZigbeeInput::setLocalOn(bool on) {
    portENTER_CRITICAL(&zbMux);
    shared.on = on;
    reportPending = true;
    portEXIT_CRITICAL(&zbMux);
    if (zbTask) xTaskNotifyGive(zbTask);
}

#elif defined(ZIGBEE_MODE_ED)
#error "Выбери Tools -> Zigbee Mode: Zigbee ZCZR (coordinator/router)"
#else

// Zigbee отключён в настройках платы: заглушка, прошивка работает без него
void ZigbeeInput::begin() {}
bool ZigbeeInput::take(ZigbeeState&) { return false; }
void ZigbeeInput::setLocalOn(bool) {}

#endif
