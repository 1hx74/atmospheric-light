#include "Input.h"

#define ENC_PHASES_PER_CLICK 2

static const int8_t ENC_TABLE[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};

Input::Input(InputState* outState, int buttonPin, int encA, int encB)
  : outState(outState),
    buttonPin(buttonPin),
    encA(encA),
    encB(encB),
    btnState(IDLE),
    pressStartTime(0),
    lastClickTime(0),
    clickCount(0),
    filteredKnob(0),
    filteredLight(0),
    lastRawButton(HIGH),
    lastDebounceTime(0)
{
}

void Input::begin() {
    pinMode(buttonPin, INPUT_PULLUP);
    pinMode(encA, INPUT_PULLUP);
    pinMode(encB, INPUT_PULLUP);
    state = {};
}

bool Input::readButton() {
    bool currentRaw = digitalRead(buttonPin);
    if (currentRaw != lastRawButton) {
        lastDebounceTime = millis();
    }
    lastRawButton = currentRaw;
    if ((millis() - lastDebounceTime) > DEBOUNCE_MS) {
        return (currentRaw == LOW);
    }
    return (btnState != IDLE && btnState != LONG);
}

void Input::update() {
    state.buttonClick = false;
    state.buttonDoubleClick = false;
    state.buttonTripleClick = false;
    state.buttonLongPress = false;
    state.buttonPressed = false;

    bool current = readButton();
    unsigned long now = millis();

    switch (btnState) {
        case IDLE:
            if (current) {
                btnState = PRESS;
                pressStartTime = now;
            } else if (clickCount > 0 && (now - lastClickTime) >= DOUBLECLICK_MS) {
                if (clickCount == 1)      state.buttonClick = true;
                else if (clickCount == 2) state.buttonDoubleClick = true;
                else if (clickCount >= 3) state.buttonTripleClick = true;
                clickCount = 0;
            }
            break;

        case PRESS:
            if (!current) {
                if ((now - pressStartTime) < LONGPRESS_MS) {
                    clickCount++;
                    lastClickTime = now;
                }
                btnState = IDLE;
            } else if ((now - pressStartTime) >= LONGPRESS_MS) {
                btnState = LONG;
                state.buttonLongPress = true;
            }
            break;

        case LONG:
            if (!current) {
                btnState = IDLE;
            }
            break;
    }

    state.buttonPressed = current;

    // энкодер
    uint8_t s = (digitalRead(encA) << 1) | digitalRead(encB);
    encHist = ((encHist << 2) | s) & 0x0F;
    encAccum += ENC_TABLE[encHist];

    state.encoderDelta = 0;
    if (encAccum >= ENC_PHASES_PER_CLICK) {
        state.encoderDelta = 1;
        encAccum = 0;
    } else if (encAccum <= -ENC_PHASES_PER_CLICK) {
        state.encoderDelta = -1;
        encAccum = 0;
    }

    *outState = state;
    
}