/**
 * @file  Display.hpp
 *
 * @brief Display Class: liga o display (TFT_eSPI) e o toque ao LVGL
 *
 * @date 12/2026
 *
 * Uso:
 *   Display display;
 *   setup(): display.begin(); ui_init();
 *   loop():  display.update();
 *
 * O LVGL não é seguro para várias tarefas: chame update() e as funções lv_* e
 * ui_* só do loop().
 */

#ifndef __DISPLAY_HPP__
#define __DISPLAY_HPP__

#include "Arduino.h"
#include <lvgl.h>

class Display {
    private:
        uint32_t lastTick;

        static void flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p);

        static void readTouch(lv_indev_drv_t *indev, lv_indev_data_t *data);

    public:
        Display();

        // Liga a luz, inicia o display, o toque e o LVGL. Retorna false se faltou memória.
        bool begin();

        // Avança o relógio do LVGL e redesenha o que mudou. Chamar sempre no loop().
        void update();

        void setBacklight(bool on);
};

#endif
