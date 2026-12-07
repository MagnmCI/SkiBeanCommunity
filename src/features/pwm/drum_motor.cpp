/*
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "drum_motor.h"

DrumMotor::DrumMotor(
    uint8_t enablePin,
    uint8_t in1Pin,
    uint8_t in2Pin,
    uint32_t frequency,
    uint8_t resolution
)
    : _enablePin(enablePin),
      _in1Pin(in1Pin),
      _in2Pin(in2Pin),
      _frequency(frequency),
      _resolution(resolution) {
}

bool DrumMotor::begin() {
    if (_initialized) {
        return true;
    }

    if (_enablePin == _in1Pin ||
        _enablePin == _in2Pin ||
        _in1Pin == _in2Pin ||
        _frequency == 0 ||
        _resolution == 0 ||
        _resolution > 8) {
        return false;
    }

    // Keep the motor disabled during initialization.
    pinMode(_enablePin, OUTPUT);
    digitalWrite(_enablePin, LOW);

    pinMode(_in1Pin, OUTPUT);
    pinMode(_in2Pin, OUTPUT);

    // Fixed motor direction.
    digitalWrite(_in1Pin, HIGH);
    digitalWrite(_in2Pin, LOW);

    if (!ledcAttach(_enablePin, _frequency, _resolution)) {
        digitalWrite(_enablePin, LOW);
        return false;
    }

    if (!ledcWrite(_enablePin, 0)) {
        ledcDetach(_enablePin);
        digitalWrite(_enablePin, LOW);
        return false;
    }

    _speed = 0;
    _initialized = true;

    return true;
}

bool DrumMotor::setSpeed(int percent) {
    if (!_initialized) {
        return false;
    }

    percent = constrain(percent, 0, 100);

    if (percent == 0) {
        stop();
        return true;
    }

    const uint32_t duty = speedToDuty(static_cast<uint8_t>(percent));

    if (!ledcWrite(_enablePin, duty)) {
        stop();
        return false;
    }

    _speed = static_cast<uint8_t>(percent);

    return true;
}

void DrumMotor::stop() {
    if (_initialized) {
        ledcWrite(_enablePin, 0);
    } else {
        digitalWrite(_enablePin, LOW);
    }

    _speed = 0;
}

bool DrumMotor::isReady() const {
    return _initialized;
}

uint8_t DrumMotor::getSpeed() const {
    return _speed;
}

uint32_t DrumMotor::speedToDuty(uint8_t percent) const {
    const uint32_t maxDuty = (1UL << _resolution) - 1;

    return (static_cast<uint32_t>(percent) * maxDuty + 50) / 100;
}