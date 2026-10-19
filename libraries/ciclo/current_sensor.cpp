/**
 * @file  current_sensor.cpp
 *
 * @brief Encoder class
 *
 * @author Thomaz Akira Furukawa <thomazakira@usp.br>
 *
 * @date 05/2022
 * 
 * @copyright MIT License
 */


#include "current_sensor.hpp"

/*****************************************
 * Class Methods Bodies Definitions
 *****************************************/

/**
 * @brief Constructor for the current sensor class
 */
current_sensor::current_sensor(uint8_t pin, uint8_t offset, uint8_t type) {
    this->pin = pin;
    this->type = type;
    this->offset = offset;
    if (type == 5) {
        this->sensitivity = 0.185;
    } else if (type == 20) {
        this->sensitivity = 0.095;
    } else if (type == 30) {
        this->sensitivity = 0.072;
    }
}

/**
 * @brief Initializes the current sensor
 */
void current_sensor::init() {
    pinMode(this->pin, INPUT);  // Configura o pino como entrada
}

/**
 * @brief Reads and returns the current
 */
float current_sensor::get_current() {
    const int sample_count = 16;
    int32_t sum = 0;
    for (int i = 0; i < sample_count; i++) {
        sum += analogRead(this->pin);
        // Spread readings across PWM phases (10 kHz); this is not synchronized sampling.
        delayMicroseconds(137);
    }
    float average = (float)sum / sample_count;
    return (average - 1850.0) * 1.39 / 122.0 - 0.2;
}

/**
 * @brief Calculates and returns the torque based on the current
 */
float current_sensor::get_torque(float acs) {
    return (float)(0.4 * acs - 0.2);
}

float current_sensor::get_torque_magnitude(float acs) {
    // Empirical estimate, not calibrated pedal torque in N.m.
    return max(0.0f, 0.4f * abs(acs) - 0.2f);
}
