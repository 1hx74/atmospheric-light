#include "FSM.h"
#include "UI.h"
#include "ZigbeeInput.h"

#define ENCODER_STEP 24

FSM::FSM(InputState* state, EffectSequence& effectSequence, Effect*& nowEffect,
         CRGB* leds, uint16_t NUM_LEDS, uint8_t* toShowUI, Favorites& favorites)
    : fsmState(LOAD),
      state(state),
      effectSequence(effectSequence),
      nowEffect(nowEffect),
      leds(leds),
      numLeds(NUM_LEDS),
      toShowUI(toShowUI),
      favorites(favorites)
{}

FSMState FSM::getState() const {
    return fsmState;
}

void FSM::setState(FSMState newState) {
    fsmState = newState;
}

bool FSM::isOn() const {
    return powered;
}

void FSM::setPower(bool on) {
    if (on == powered) return;
    powered = on;
    if (!on) return;
    demoLastSwitch = millis();              // демо не должно сразу переключиться
    if (nowEffect) nowEffect->begin(leds, numLeds);   // чистый старт, value и режим те же
}

// режим от хаба: избранное / демо / подборка / слот цвета; без служебных анимаций (они только у кнопки)
void FSM::selectMode(uint8_t mode, const PackEntry* p, uint8_t n) {
    if (fsmState == LOAD) return;
    if (mode >= ZB_MODE_COLOR0) {
        int cnt = 0, k, idx = -1;
        for (int i = 0; i < EFFECT_COUNT; i++) cnt += favorites.has(i);
        if (!cnt) return;   // избранного нет — слот ничего не выбирает
        k = (mode - ZB_MODE_COLOR0) % cnt;   // слотов больше, чем избранных — по кругу
        for (int i = 0; i < EFFECT_COUNT && idx < 0; i++) if (favorites.has(i) && k-- == 0) idx = i;
        if (fsmState == MANUAL && idx == effectSequence.index()) return;
        if (idx != effectSequence.index()) selectEffect(effectSequence.select(idx));
        setState(MANUAL);
    } else if (mode == ZB_MODE_DEMO) {
        if (fsmState == DEMO) return;
        demoLastSwitch = millis();
        setState(DEMO);
    } else if (mode == ZB_MODE_FAV || mode == ZB_MODE_NY || mode == ZB_MODE_HW) {
        if (mode == ZB_MODE_FAV) { p = nullptr; n = 0; }
        if (fsmState == FAVORITE && pack == p) return;   // уже в этой подборке / избранном
        if (p && !n) return;   // пустая подборка — ничего не меняем
        pack = p;
        packLen = n;
        packAt = 0;
        if (!selectPackAt(0) && !selectNextFavorite()) return;   // с первого элемента, со своим value
        demoLastSwitch = millis();
        setState(FAVORITE);
    }
}

void FSM::update() {
    if (!state || !powered) return;

    if (state->encoderDelta != 0) {
        int32_t v = (int32_t)value + state->encoderDelta * ENCODER_STEP;
        value = constrain(v, 0, 1023);
    }

    if (state->buttonLongPress && fsmState != LOAD) toggleFavorite();   // избранное одинаково во всех режимах

    switch (fsmState) {
        case LOAD:
            selectEffect(effectSequence.current());
            toShowUI[static_cast<int>(UIAnimation::LOAD_EFFECT)] += 1;

            if (favorites.has(effectSequence.index()) || selectNextFavorite()) {
                demoLastSwitch = millis();
                setState(FAVORITE);
            } else {
                setState(MANUAL);
            }
            break;

        case MANUAL:
            if (state->buttonClick) {
                selectEffect(effectSequence.next());
                localReport = ZB_MODE_MANUAL;
            } else if (state->buttonDoubleClick) {
                selectEffect(effectSequence.prev());
                localReport = ZB_MODE_MANUAL;
            } else if (state->buttonTripleClick) {
                demoLastSwitch = millis();
                setState(DEMO);
                toShowUI[static_cast<int>(UIAnimation::DEMO_EFFECT)] += 1;
                localReport = ZB_MODE_DEMO;
            }
            nowEffect->update(value);
            break;

        case DEMO: {
            unsigned long now = millis();
            if (state->buttonClick || state->buttonDoubleClick) {
                setState(MANUAL);
                toShowUI[static_cast<int>(UIAnimation::MANUAL_EFFECT)] += 1;
                localReport = ZB_MODE_MANUAL;
                break;
            }
            if (now - demoLastSwitch >= DEMO_INTERVAL) {
                demoLastSwitch = now;
                selectEffect(effectSequence.next());   // автоцикл демо хабу не сообщаем: зона CT та же
            }
            nowEffect->update(value);
            break;
        }

        case FAVORITE: {
            unsigned long now = millis();

            if (state->buttonClick || state->buttonDoubleClick) {
                setState(MANUAL);
                toShowUI[static_cast<int>(UIAnimation::MANUAL_EFFECT)] += 1;
                localReport = ZB_MODE_MANUAL;
                break;
            }
            if (state->buttonTripleClick) {
                demoLastSwitch = now;
                setState(DEMO);
                toShowUI[static_cast<int>(UIAnimation::DEMO_EFFECT)] += 1;
                localReport = ZB_MODE_DEMO;
                break;
            }

            if (now - demoLastSwitch >= DEMO_INTERVAL) {
                demoLastSwitch = now;
                if (!selectNextFavorite()) {
                    selectEffect(effectSequence.next());
                }
            }

            nowEffect->update(value);
            break;
        }
    }
}

void FSM::selectEffect(Effect* e, int v) {
    nowEffect = e;
    nowEffect->begin(leds, numLeds);

    int idx = effectSequence.index();
    // подборка задаёт своё value; иначе избранное или 512
    value = v >= 0 ? constrain(v, 0, 1023) : favorites.has(idx) ? favorites.get(idx) : EFFECT_DEFAULT_VALUE;
}

void FSM::toggleFavorite() {
    int idx = effectSequence.index();

    if (favorites.has(idx)) {
        favorites.remove(idx);
        toShowUI[static_cast<int>(UIAnimation::FAV_REMOVE_EFFECT)] += 1;
    } else {
        favorites.set(idx, value);
        toShowUI[static_cast<int>(UIAnimation::FAV_ADD_EFFECT)] += 1;
    }
}

bool FSM::selectPackAt(uint8_t i) {
    if (!pack || i >= packLen) return false;
    int idx = pack[i].idx;
    if (idx < 0 || idx >= EFFECT_COUNT) return false;
    packAt = i;
    selectEffect(effectSequence.select(idx), pack[i].value);   // всегда value из подборки
    return true;
}

bool FSM::selectNextFavorite() {
    int before = effectSequence.index();
    if (pack) {
        for (uint8_t i = 1; i <= packLen; i++)
            if (selectPackAt((packAt + i) % packLen)) return true;
        return false;
    }
    for (int i = 0; i < EFFECT_COUNT; i++) {
        Effect* e = effectSequence.next();
        int idx = effectSequence.index();
        if (favorites.has(idx)) {
            if (idx != before) selectEffect(e);
            return true;
        }
    }
    return false;
}
uint8_t FSM::takeLocalReport() {
    uint8_t m = localReport;
    localReport = ZB_MODE_NONE;
    return m;
}
