/**
 * @file  Touch.cpp
 *
 * @brief Touch Class: leitura do controlador de toque XPT2046 por software
 *
 * @date 12/2026
 */

#include "Touch.hpp"
#include "config.hpp"

Touch::Touch(int clk, int mosi, int miso, int cs, int irq)
    : clk(clk), mosi(mosi), miso(miso), cs(cs), irq(irq), pressed(false) {}

void Touch::begin() {
    pinMode(clk, OUTPUT);
    pinMode(mosi, OUTPUT);
    pinMode(cs, OUTPUT);
    pinMode(miso, INPUT);
    pinMode(irq, INPUT);
    digitalWrite(cs, HIGH);
    digitalWrite(clk, LOW);
}

// SPI modo 0 por software, bit mais significativo primeiro
uint32_t Touch::transfer(uint32_t out, int bits) {
    uint32_t in = 0;
    for (int i = bits - 1; i >= 0; i--) {
        digitalWrite(mosi, (out >> i) & 1);
        delayMicroseconds(1);
        digitalWrite(clk, HIGH);
        in = (in << 1) | (digitalRead(miso) ? 1 : 0);
        delayMicroseconds(1);
        digitalWrite(clk, LOW);
    }
    return in;
}

// Média do par de leituras mais próximas entre si
int16_t Touch::bestTwoAvg(int16_t x, int16_t y, int16_t z) {
    int16_t da = (x > y) ? x - y : y - x;
    int16_t db = (x > z) ? x - z : z - x;
    int16_t dc = (z > y) ? z - y : y - z;
    if (da <= db && da <= dc) return (x + y) >> 1;
    if (db <= da && db <= dc) return (x + z) >> 1;
    return (y + z) >> 1;
}

bool Touch::readRaw(int16_t &x, int16_t &y) {
    // IRQ fica em nível baixo enquanto a tela está sendo tocada
    if (!pressed && digitalRead(irq) == HIGH) return false;

    int16_t data[6];
    digitalWrite(cs, LOW);
    transfer(0xB1, 8);                                // Z1
    int16_t z1 = transfer(0xC1, 16) >> 3;             // Z2
    int z = z1 + 4095;
    int16_t z2 = transfer(0x91, 16) >> 3;             // X
    z -= z2;
    if (z >= TOUCH_Z_THRESHOLD) {
        transfer(0x91, 16);                           // primeira leitura descartada
        data[0] = transfer(0xD1, 16) >> 3;
        data[1] = transfer(0x91, 16) >> 3;
        data[2] = transfer(0xD1, 16) >> 3;
        data[3] = transfer(0x91, 16) >> 3;
    } else {
        data[0] = data[1] = data[2] = data[3] = 0;
    }
    data[4] = transfer(0xD0, 16) >> 3;                // última leitura, desliga
    data[5] = transfer(0, 16) >> 3;
    digitalWrite(cs, HIGH);

    pressed = (z >= TOUCH_Z_THRESHOLD);
    if (!pressed) return false;

    // rotação 1 da XPT2046_Touchscreen
    x = bestTwoAvg(data[0], data[2], data[4]);
    y = bestTwoAvg(data[1], data[3], data[5]);
    return true;
}

bool Touch::read(int16_t &x, int16_t &y) {
    int16_t rx, ry;
    if (!readRaw(rx, ry)) return false;
    x = constrain(map(rx, TOUCH_X_MIN, TOUCH_X_MAX, 0, SCREEN_WIDTH - 1), 0, SCREEN_WIDTH - 1);
    y = constrain(map(ry, TOUCH_Y_MIN, TOUCH_Y_MAX, 0, SCREEN_HEIGHT - 1), 0, SCREEN_HEIGHT - 1);
    return true;
}
