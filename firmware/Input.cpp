#include "Input.h"

Input::Input(InputState* outState, int buttonPin, int knobPin)
  : outState(outState),
    buttonPin(buttonPin),
    knobPin(knobPin),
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
    pinMode(knobPin, INPUT);
    state = {};
    filteredKnob = analogRead(knobPin);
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

    // analog + filter
    int rawKnob = analogRead(knobPin);
    filteredKnob = FILTER_ALPHA * rawKnob + (1 - FILTER_ALPHA) * filteredKnob;
    state.knobAngle = (uint16_t)filteredKnob;

    *outState = state;
}
