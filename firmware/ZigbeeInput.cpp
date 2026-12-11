#include "ZigbeeInput.h"

#if defined(ZIGBEE_MODE_ZCZR)

#include "Zigbee.h"
#include "esp_ieee802154.h"
extern "C" {
#include "zboss_api.h"   // буфер сырой команды
}
#include <string.h>

// #define ZB_DEBUG   // раскомментируй: время команд хаба и колбэков атрибутов в Serial 115200
#ifdef ZB_DEBUG
#define ZB_LOG(...) Serial.printf(__VA_ARGS__)
#else
#define ZB_LOG(...)
#endif

#define ZB_ENDPOINT 10
#define ZB_START_DELAY_MS 3000   // стек стартует после фейда загрузки, чтобы не рвать кадры
#define ZB_REPORT_GAP_MS 500     // пауза после connect/команды и между повторами
#define ZB_XY_WAIT_MS 30         // ждать вторую координату XY, только если пришла одна
#define ZB_REPORT_TRIES 3        // успешных отчётов на событие: первый мог уйти в пустоту

static ZigbeeColorDimmableLight zbLight(ZB_ENDPOINT);
static portMUX_TYPE zbMux = portMUX_INITIALIZER_UNLOCKED;
static ZigbeeState shared = {true, ZB_LEVEL_MAX, 255, 255, 255, false, false, ZB_MODE_NONE, false};  // старт: включено, 100%
static bool reportPending = true;       // первый отчёт хабу после старта
static uint8_t reportLeft = 0;          // сколько успешных отчётов ещё нужно
static uint32_t reportAt = 0;           // не раньше этого millis
static TaskHandle_t zbTask = nullptr;
static uint32_t modeAt = 0;             // когда сменился режим
static uint32_t modeWait = 0;           // 0 — применить сразу (CT или уже обе координаты XY)
static uint16_t seenX = 0xFFFF, seenY = 0xFFFF;
static uint8_t xyFresh = 0;             // бит 0 — новое X, бит 1 — новое Y
static uint32_t cmdUntil = 0;           // до этого millis шаги плавного перехода цвета не выбирают режим
static uint8_t colorRep = 0;            // 0 — нет, 1 — температура, 2 — XY
static uint16_t colorA, colorB;         // миреды или x,y

// Поставить отчёт в очередь; вызывать под zbMux
static void askReport(uint8_t tries, uint32_t delayMs = ZB_REPORT_GAP_MS) {
    reportPending = true;
    if (reportLeft < tries) reportLeft = tries;
    reportAt = millis() + delayMs;
}

// Явный Report Attributes: setLight пишет локально, хабу сам может не сказать
static bool reportAttr(uint16_t cluster, uint16_t attr) {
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
}

static bool reportOnLevel() {
    bool ok = reportAttr(ESP_ZB_ZCL_CLUSTER_ID_ON_OFF, ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID);
    return reportAttr(ESP_ZB_ZCL_CLUSTER_ID_LEVEL_CONTROL, ESP_ZB_ZCL_ATTR_LEVEL_CONTROL_CURRENT_LEVEL_ID) && ok;
}

static bool reportColor(uint8_t kind) {
    bool ok = reportAttr(ESP_ZB_ZCL_CLUSTER_ID_COLOR_CONTROL, ESP_ZB_ZCL_ATTR_COLOR_CONTROL_COLOR_MODE_ID);
    if (kind == 1)
        return reportAttr(ESP_ZB_ZCL_CLUSTER_ID_COLOR_CONTROL, ESP_ZB_ZCL_ATTR_COLOR_CONTROL_COLOR_TEMPERATURE_ID) && ok;
    ok = reportAttr(ESP_ZB_ZCL_CLUSTER_ID_COLOR_CONTROL, ESP_ZB_ZCL_ATTR_COLOR_CONTROL_CURRENT_X_ID) && ok;
    return reportAttr(ESP_ZB_ZCL_CLUSTER_ID_COLOR_CONTROL, ESP_ZB_ZCL_ATTR_COLOR_CONTROL_CURRENT_Y_ID) && ok;
}

// Режим от хаба в shared; вызывать под zbMux
static void pushMode(int mode, uint32_t wait) {
    if (mode >= 0 && mode != shared.mode) {   // тот же режим (яркость, вкл/выкл) не перезапускаем
        shared.mode = mode;
        shared.modePending = true;
        modeAt = millis();
        modeWait = wait;
    } else if (mode >= 0 && shared.modePending && wait == 0) {
        modeWait = 0;   // вторая координата подтвердила режим — больше не ждём
    }
}

// Запись команды хаба в shared: только копируем и выходим, FastLED не трогаем
static void store(bool on, uint8_t level, uint8_t r, uint8_t g, uint8_t b, int mode, uint32_t wait = 0) {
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
    pushMode(mode, wait);
    portEXIT_CRITICAL(&zbMux);
    if (fix && zbTask) xTaskNotifyGive(zbTask);
}

// Атрибут цвета прямо из стека (в колбэке замок Zigbee уже у стека, свой брать нельзя)
static uint16_t colorAttr(uint16_t id) {
    esp_zb_zcl_attr_t* a = esp_zb_zcl_get_attribute(ZB_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_COLOR_CONTROL, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE, id);
    return a && a->data_p ? *(uint16_t*)a->data_p : 0;
}

// XY -> RGB без обрезки: яркость пересчитываем так, чтобы max канал = 255 (как у приложения)
// Оттенок и насыщенность из этого RGB -> слот цвета 4..21; почти белое (s<6%) не выбор режима (-1)
static int xyMode(uint16_t xi, uint16_t yi, uint8_t* v) {
    float x = xi / 65535.0f, y = yi / 65535.0f;
    if (y <= 0) return -1;
    float X = x / y, Z = (1 - x - y) / y;
    float c[3] = {3.2406f * X - 1.5372f - 0.4986f * Z, -0.9689f * X + 1.8758f + 0.0415f * Z, 0.0557f * X - 0.2040f + 1.0570f * Z};
    float m = max(c[0], max(c[1], c[2]));
    if (m <= 0) return -1;
    for (int i = 0; i < 3; i++) {
        float l = max(c[i], 0.0f) / m;   // линейный 0..1
        v[i] = (l <= 0.0031308f ? 12.92f * l : 1.055f * powf(l, 1 / 2.4f) - 0.055f) * 255 + 0.5f;   // sRGB-гамма
    }
    uint8_t mn = min(v[0], min(v[1], v[2])), mx = max(v[0], max(v[1], v[2]));
    if (255 * (mx - mn) / mx < 15) return -1;
    int h = v[0] == mx ? 60 * (v[1] - v[2]) / (mx - mn) : v[1] == mx ? 120 + 60 * (v[2] - v[0]) / (mx - mn) : 240 + 60 * (v[0] - v[1]) / (mx - mn);
    if (h < 0) h += 360;
    int hue = ((h + 30) % 360) / 60;   // 6 зон по 60°: красный, жёлтый, зелёный, голубой, синий, фиолет
    int s = 255 - mn;   // mx = 255
    return ZB_MODE_COLOR0 + (s < 87 ? 2 : s < 171 ? 1 : 0) * 6 + hue;   // ряд (макс/сред/мин) * 6 + оттенок
}

// 4 равные зоны по кельвинам 2000..6500: избранное, демо, новый год, хеллоуин
static int ctMode(uint16_t mireds) {
    return constrain((10000000 / max<uint16_t>(mireds, 1) - 2000) / 1125, 0, 3);
}

static void onRgb(bool on, uint8_t, uint8_t, uint8_t, uint8_t level) {
    if (xTaskGetCurrentTaskHandle() == zbTask) return;   // эхо нашего отчёта
    uint16_t xi = colorAttr(ESP_ZB_ZCL_ATTR_COLOR_CONTROL_CURRENT_X_ID);
    uint16_t yi = colorAttr(ESP_ZB_ZCL_ATTR_COLOR_CONTROL_CURRENT_Y_ID);
    if (xi != seenX) { seenX = xi; xyFresh |= 1; }
    if (yi != seenY) { seenY = yi; xyFresh |= 2; }
    uint8_t v[3] = {255, 255, 255};
    int mode = xyMode(xi, yi, v);
    ZB_LOG("[%lu] ATTR xy=%u,%u mode=%d fresh=%u\n", millis(), xi, yi, mode, xyFresh);
    if ((int32_t)(millis() - cmdUntil) < 0) mode = -1;   // шаг перехода: режим уже выбран командой
    uint32_t wait = xyFresh == 3 ? 0 : ZB_XY_WAIT_MS;   // обе координаты — сразу, одну не применяем
    if (xyFresh == 3) xyFresh = 0;
    store(on, level, v[0], v[1], v[2], mode, wait);
}

// миреды -> кельвины -> RGB (аппроксимация Tanner Helland)
static void onTemp(bool on, uint8_t level, uint16_t mireds) {
    float t = 10000.0f / max<uint16_t>(mireds, 1);   // кельвины / 100
    float r = t <= 66 ? 255 : 329.698727f * powf(t - 60, -0.1332048f);
    float g = t <= 66 ? 99.470802f * logf(t) - 161.119568f : 288.122170f * powf(t - 60, -0.0755148f);
    float b = t >= 66 ? 255 : t <= 19 ? 0 : 138.517731f * logf(t - 10) - 305.044793f;
    ZB_LOG("[%lu] ATTR mireds=%u\n", millis(), mireds);
    store(on, level, constrain((int)r, 0, 255), constrain((int)g, 0, 255), constrain((int)b, 0, 255), (int32_t)(millis() - cmdUntil) < 0 ? -1 : ctMode(mireds));
}

// Сырая ZCL-команда до стека: Move to Color / Move to Color Temp — режим по целевому значению сразу,
// время перехода обнуляем: стек иначе плавно гонит атрибуты и режим менялся бы только в конце (или через чужие оттенки)
static bool onRawCmd(uint8_t bufid) {
    zb_zcl_parsed_hdr_t* h = ZB_BUF_GET_PARAM(bufid, zb_zcl_parsed_hdr_t);
    if (h->cluster_id != ESP_ZB_ZCL_CLUSTER_ID_COLOR_CONTROL || h->is_common_command || h->addr_data.common_data.dst_endpoint != ZB_ENDPOINT) return false;
    uint8_t* d = (uint8_t*)zb_buf_begin(bufid);
    uint16_t len = zb_buf_len(bufid), t = 0, a, b;
    int mode;
    if (h->cmd_id == ESP_ZB_ZCL_CMD_COLOR_CONTROL_MOVE_TO_COLOR && len >= 6) {
        memcpy(&a, d, 2); memcpy(&b, d + 2, 2); memcpy(&t, d + 4, 2);
        uint8_t v[3];
        mode = xyMode(a, b, v);
        seenX = a; seenY = b; xyFresh = 0;   // обе координаты уже учтены
        memset(d + 4, 0, 2);
    } else if (h->cmd_id == ESP_ZB_ZCL_CMD_COLOR_CONTROL_MOVE_TO_COLOR_TEMPERATURE && len >= 4) {
        memcpy(&a, d, 2); memcpy(&t, d + 2, 2);
        mode = ctMode(a);
        memset(d + 2, 0, 2);
    } else return false;   // остальное стек делает сам
    ZB_LOG("[%lu] RAW cmd=0x%02x mode=%d t=%u\n", millis(), h->cmd_id, mode, t);
    portENTER_CRITICAL(&zbMux);
    cmdUntil = millis() + min<uint32_t>(t, 50) * 100 + 200;   // если стек всё же пойдёт плавно — промежуточные шаги игнорируем
    pushMode(mode, 0);
    portEXIT_CRITICAL(&zbMux);
    return false;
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
    esp_zb_raw_command_handler_register(onRawCmd);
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
        uint8_t cr = colorRep;
        uint16_t ca = colorA, cb = colorB;
        portEXIT_CRITICAL(&zbMux);
        if (rep) {
            bool ok = true;
            if (cr == 0) {
                uint8_t mode = zbLight.getLightColorMode();
                uint16_t ct = zbLight.getLightColorTemperature();
                ok = zbLight.setLight(st.on, st.level, st.r, st.g, st.b);   // вкл/выкл и level вместе
                if (mode == ZIGBEE_COLOR_MODE_TEMPERATURE) zbLight.setLightColorTemperature(ct);   // режим Алисы не сбиваем
                ok = reportOnLevel() && ok;   // явно сказать хабу on и level
            } else if (cr == 1) {
                ok = zbLight.setLightColorTemperature(ca);
                ok = reportColor(1) && ok;
            } else {
                ok = zbLight.setLightColor(st.r, st.g, st.b);   // on/level те же, режим XY
                seenX = colorAttr(ESP_ZB_ZCL_ATTR_COLOR_CONTROL_CURRENT_X_ID);
                seenY = colorAttr(ESP_ZB_ZCL_ATTR_COLOR_CONTROL_CURRENT_Y_ID);
                xyFresh = 0;
                ok = reportColor(2) && ok;
            }
            portENTER_CRITICAL(&zbMux);
            if (shared.on != st.on || shared.level != st.level) {
                askReport(reportLeft ? reportLeft : 1);   // за время отправки пришла команда хаба
            } else if (ok) {
                if (reportLeft) reportLeft--;
                if (reportLeft) {             // подтверждающий повтор: первый мог не дойти
                    reportPending = true;
                    reportAt = millis() + ZB_REPORT_GAP_MS;
                } else colorRep = 0;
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
#ifdef ZB_DEBUG
    Serial.begin(115200);
#endif
    xTaskCreate(zbRun, "ZbInput", 6144, nullptr, 2, &zbTask);
}

bool ZigbeeInput::take(ZigbeeState& out) {
    portENTER_CRITICAL(&zbMux);
    bool mode = shared.modePending && (int32_t)(millis() - modeAt) >= (int32_t)modeWait;
    shared.modePending &= !mode;
    out = shared;
    out.modePending = mode;
    bool any = shared.onPending || shared.lightPending || mode;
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

void ZigbeeInput::reportLocalMode(uint8_t mode) {
    static const uint16_t ctMid[] = {390, 271, 208, 168};   // середины зон: ~2564K, 3690K, 4808K, 5952K
    static const uint8_t hueRgb[6][3] = {   // чистые цвета ряда 0, как в зонах оттенка
        {255, 0, 0}, {255, 255, 0}, {0, 255, 0}, {0, 255, 255}, {0, 0, 255}, {255, 0, 255}
    };
    if (mode > ZB_MODE_HW && (mode < ZB_MODE_COLOR0 || mode >= ZB_MODE_COLOR0 + 18)) return;
    portENTER_CRITICAL(&zbMux);
    shared.mode = mode;
    shared.modePending = false;   // наш отчёт не должен снова сменить режим
    cmdUntil = millis() + 200;
    if (mode <= ZB_MODE_HW) {
        colorRep = 1;
        colorA = ctMid[mode];
    } else {
        const uint8_t* c = hueRgb[(mode - ZB_MODE_COLOR0) % 6];
        shared.r = c[0]; shared.g = c[1]; shared.b = c[2];
        colorRep = 2;
    }
    askReport(ZB_REPORT_TRIES, 0);   // уже в сети — без паузы 500 мс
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
void ZigbeeInput::reportLocalMode(uint8_t) {}

#endif
