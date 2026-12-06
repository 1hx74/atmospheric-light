#include "ZigbeeInput.h"

#if defined(ZIGBEE_MODE_ZCZR)

#include "Zigbee.h"
#include "esp_ieee802154.h"
#include <string.h>

#define ZB_ENDPOINT 10
#define ZB_START_DELAY_MS 3000   // стек стартует после фейда загрузки, чтобы не рвать кадры
#define ZB_REPORT_GAP_MS 500     // пауза после connect/команды и между повторами
#define ZB_REPORT_TRIES 3        // успешных отчётов на событие: первый мог уйти в пустоту

static ZigbeeColorDimmableLight zbLight(ZB_ENDPOINT);
static portMUX_TYPE zbMux = portMUX_INITIALIZER_UNLOCKED;
static ZigbeeState shared = {true, ZB_LEVEL_MAX, 255, 255, 255, false, false};  // старт: включено, 100%
static bool reportPending = true;       // первый отчёт хабу после старта
static uint8_t reportLeft = 0;          // сколько успешных отчётов ещё нужно
static uint32_t reportAt = 0;           // не раньше этого millis
static TaskHandle_t zbTask = nullptr;

// Поставить отчёт в очередь; вызывать под zbMux
static void askReport(uint8_t tries) {
    reportPending = true;
    if (reportLeft < tries) reportLeft = tries;
    reportAt = millis() + ZB_REPORT_GAP_MS;
}

// Явный Report Attributes: setLight пишет локально, хабу сам может не сказать
static bool reportOnLevel() {
    auto send = [](uint16_t cluster, uint16_t attr) -> bool {
        esp_zb_zcl_report_attr_cmd_t cmd;
        memset(&cmd, 0, sizeof(cmd));
        cmd.address_mode = ESP_ZB_APS_ADDR_MODE_DST_ADDR_ENDP_NOT_PRESENT;
        cmd.attributeID = attr;
        cmd.direction = ESP_ZB_ZCL_CMD_DIRECTION_TO_CLI;
        cmd.clusterID = cluster;
        cmd.zcl_basic_cmd.src_endpoint = ZB_ENDPOINT;
        cmd.manuf_code = ESP_ZB_ZCL_ATTR_NON_MANUFACTURER_SPECIFIC;
        if (!esp_zb_lock_acquire(pdMS_TO_TICKS(200))) return false;
        esp_err_t err = esp_zb_zcl_report_attr_cmd_req(&cmd);
        esp_zb_lock_release();
        return err == ESP_OK;
    };
    bool ok = send(ESP_ZB_ZCL_CLUSTER_ID_ON_OFF, ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID);
    return send(ESP_ZB_ZCL_CLUSTER_ID_LEVEL_CONTROL, ESP_ZB_ZCL_ATTR_LEVEL_CONTROL_CURRENT_LEVEL_ID) && ok;
}

// Запись команды хаба в shared: только копируем и выходим, FastLED не трогаем
static void store(bool on, uint8_t level, uint8_t r, uint8_t g, uint8_t b) {
    // эхо нашего же отчёта (вызов из zbTask) игнорируем
    if (xTaskGetCurrentTaskHandle() == zbTask) return;
    bool fix = level < ZB_LEVEL_MIN || level > ZB_LEVEL_MAX;   // 0/1 — след Off, 255 невалиден
    portENTER_CRITICAL(&zbMux);
    level = level < ZB_LEVEL_MIN ? shared.level : min<uint8_t>(level, ZB_LEVEL_MAX);   // при Off держим прежний level
    if (fix) askReport(ZB_REPORT_TRIES);   // вернуть хабу фактический level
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
    if (fix && zbTask) xTaskNotifyGive(zbTask);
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
    if (!Zigbee.begin(ZIGBEE_ROUTER)) vTaskSuspend(nullptr);   // не delete: setLocalOn шлёт notify на этот handle

    // атрибуты сразу = факт (дефолт библиотеки 0xFF хаб может отвергнуть)
    portENTER_CRITICAL(&zbMux);
    ZigbeeState boot = shared;
    portEXIT_CRITICAL(&zbMux);
    zbLight.setLight(boot.on, boot.level, boot.r, boot.g, boot.b);

    // сеть в NVS есть — просто подключаемся, иначе ищем её в окне сопряжения
    esp_zb_lock_acquire(portMAX_DELAY);
    bool pairing = esp_zb_bdb_is_factory_new();
    esp_zb_lock_release();

    bool wasConn = false;
    for (;;) {
        if (pairing) {
            if (Zigbee.connected()) {
                pairing = false;
            } else if (millis() >= ZB_PAIR_TIMEOUT_MS) {
                radioOff();
                vTaskSuspend(nullptr);
            }
        }

        ZigbeeState st;
        bool conn = Zigbee.connected();
        bool rep;
        portENTER_CRITICAL(&zbMux);
        if (conn && !wasConn) askReport(ZB_REPORT_TRIES);   // connected() на ребуте раньше, чем эфир и биндинги
        wasConn = conn;
        rep = reportPending && conn && reportLeft && (int32_t)(millis() - reportAt) >= 0;
        if (rep) reportPending = false;
        st = shared;
        portEXIT_CRITICAL(&zbMux);
        if (rep) {
            uint8_t mode = zbLight.getLightColorMode();
            uint16_t ct = zbLight.getLightColorTemperature();
            bool ok = zbLight.setLight(st.on, st.level, st.r, st.g, st.b);   // вкл/выкл и level вместе
            if (mode == ZIGBEE_COLOR_MODE_TEMPERATURE) zbLight.setLightColorTemperature(ct);   // режим Алисы не сбиваем
            ok = reportOnLevel() && ok;   // явно сказать хабу on и level
            portENTER_CRITICAL(&zbMux);
            if (shared.on != st.on || shared.level != st.level) {
                askReport(reportLeft ? reportLeft : 1);   // за время отправки пришла команда хаба
            } else if (ok) {
                if (reportLeft) reportLeft--;
                if (reportLeft) {             // подтверждающий повтор: первый мог не дойти
                    reportPending = true;
                    reportAt = millis() + ZB_REPORT_GAP_MS;
                }
            } else {
                reportPending = true;         // не дошло — повторим, счётчик не трогаем
                reportAt = millis() + ZB_REPORT_GAP_MS;
            }
            portEXIT_CRITICAL(&zbMux);
        }

        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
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
    askReport(ZB_REPORT_TRIES);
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
