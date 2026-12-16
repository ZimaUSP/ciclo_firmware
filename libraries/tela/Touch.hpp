/**
 * @file  Touch.hpp
 *
 * @brief Touch Class: leitura do controlador de toque XPT2046 por software
 *
 * @date 12/2026
 *
 * O XPT2046 da E32R28T fica em pinos próprios (25/32/39/33). O barramento VSPI,
 * que a biblioteca XPT2046_Touchscreen usaria, ficou com o cartão SD, então
 * a comunicação é feita por software. A sequência de comandos, a média e a
 * rotação são as mesmas da XPT2046_Touchscreen 1.4 (rotação 1), então a
 * calibração continua valendo.
 */

#ifndef __TOUCH_HPP__
#define __TOUCH_HPP__

#include "Arduino.h"

class Touch {
    private:
        int clk, mosi, miso, cs, irq;
        bool pressed;

        uint32_t transfer(uint32_t out, int bits);

        static int16_t bestTwoAvg(int16_t x, int16_t y, int16_t z);

    public:
        Touch(int clk, int mosi, int miso, int cs, int irq);

        void begin();

        // true se a tela está sendo tocada; coordenadas brutas de 0 a 4095
        bool readRaw(int16_t &x, int16_t &y);

        // true se a tela está sendo tocada; coordenadas em pixels da tela
        bool read(int16_t &x, int16_t &y);
};

#endif
