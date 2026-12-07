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

#pragma once

#include <Arduino.h>

class DrumMotor {
public:
    static constexpr uint32_t DEFAULT_PWM_FREQUENCY = 20000;
    static constexpr uint8_t DEFAULT_PWM_RESOLUTION = 8;

    DrumMotor(
        uint8_t enablePin,
        uint8_t in1Pin,
        uint8_t in2Pin,
        uint32_t frequency = DEFAULT_PWM_FREQUENCY,
        uint8_t resolution = DEFAULT_PWM_RESOLUTION
    );

    bool begin();

    // Set motor speed as a percentage (0-100).
    bool setSpeed(int percent);

    // Stop the motor while retaining the LEDC configuration.
    void stop();

    bool isReady() const;
    uint8_t getSpeed() const;

private:
    uint8_t _enablePin;
    uint8_t _in1Pin;
    uint8_t _in2Pin;

    uint32_t _frequency;
    uint8_t _resolution;

    uint8_t _speed = 0;
    bool _initialized = false;

    uint32_t speedToDuty(uint8_t percent) const;
};