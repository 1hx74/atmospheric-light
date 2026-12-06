#include "FSM.h"
#include "UI.h"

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
            if (state->buttonClick)            selectEffect(effectSequence.next());
            else if (state->buttonDoubleClick) selectEffect(effectSequence.prev());
            else if (state->buttonTripleClick) {
                demoLastSwitch = millis();
                setState(DEMO);
                toShowUI[static_cast<int>(UIAnimation::DEMO_EFFECT)] += 1;
            }
            nowEffect->update(value);
            break;

        case DEMO: {
            unsigned long now = millis();
            if (state->buttonClick || state->buttonDoubleClick) {
                setState(MANUAL);
                toShowUI[static_cast<int>(UIAnimation::MANUAL_EFFECT)] += 1;
                break;
            }
            if (now - demoLastSwitch >= DEMO_INTERVAL) {
                demoLastSwitch = now;
                selectEffect(effectSequence.next());
            }
            nowEffect->update(value);
            break;
        }

        case FAVORITE: {
            unsigned long now = millis();

            if (state->buttonClick || state->buttonDoubleClick) {
                setState(MANUAL);
                toShowUI[static_cast<int>(UIAnimation::MANUAL_EFFECT)] += 1;
                break;
            }
            if (state->buttonTripleClick) {
                demoLastSwitch = now;
                setState(DEMO);
                toShowUI[static_cast<int>(UIAnimation::DEMO_EFFECT)] += 1;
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

void FSM::selectEffect(Effect* e) {
    nowEffect = e;
    nowEffect->begin(leds, numLeds);

    int idx = effectSequence.index();
    value = favorites.has(idx) ? favorites.get(idx) : EFFECT_DEFAULT_VALUE;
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

bool FSM::selectNextFavorite() {
    int before = effectSequence.index();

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