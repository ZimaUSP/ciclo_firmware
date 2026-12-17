/**
 * @file  Display.cpp
 *
 * @brief Display Class: liga o display (TFT_eSPI) e o toque ao LVGL
 *
 * @date 12/2026
 */

#include "Display.hpp"
#include "Touch.hpp"
#include "config.hpp"
#include <TFT_eSPI.h>

static TFT_eSPI tft = TFT_eSPI();
static Touch touch(TOUCH_CLK, TOUCH_MOSI, TOUCH_MISO, TOUCH_CS, TOUCH_IRQ);

static lv_disp_draw_buf_t drawBuf;
static lv_disp_drv_t dispDrv;
static lv_indev_drv_t indevDrv;

Display::Display() : lastTick(0) {}

void Display::setBacklight(bool on) {
    pinMode(TFT_BL, OUTPUT);                 // TFT_BL (21) vem do User_Setup.h
    digitalWrite(TFT_BL, on ? HIGH : LOW);
}

bool Display::begin() {
    setBacklight(true);

    tft.init();
    tft.setRotation(SCREEN_ROTATION);
    tft.fillScreen(TFT_BLACK);

    touch.begin();

    lv_init();

    // Buffer de desenho: 320 x 20 pixels de 32 bits = 25 KB. Alocado aqui, e não
    // como array fixo, porque a RAM estática não comporta LVGL + Wi-Fi + buffer.
    const uint32_t pixels = SCREEN_WIDTH * DRAW_BUFFER_LINES;
    lv_color_t *buf = (lv_color_t *)heap_caps_malloc(
        pixels * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (buf == NULL) {
        Serial.println("ERRO: sem memoria para o buffer do display");
        return false;
    }
    lv_disp_draw_buf_init(&drawBuf, buf, NULL, pixels);

    lv_disp_drv_init(&dispDrv);
    dispDrv.hor_res = SCREEN_WIDTH;
    dispDrv.ver_res = SCREEN_HEIGHT;
    dispDrv.flush_cb = flush;
    dispDrv.draw_buf = &drawBuf;
    lv_disp_drv_register(&dispDrv);

    lv_indev_drv_init(&indevDrv);
    indevDrv.type = LV_INDEV_TYPE_POINTER;
    indevDrv.read_cb = readTouch;
    lv_indev_drv_register(&indevDrv);

    lastTick = millis();
    return true;
}

void Display::update() {
    uint32_t now = millis();
    lv_tick_inc(now - lastTick);
    lastTick = now;
    lv_timer_handler();
}

// LVGL está em 32 bits; o display recebe RGB565 (16 bits)
void Display::flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
    uint32_t w = area->x2 - area->x1 + 1;
    uint32_t h = area->y2 - area->y1 + 1;
    static uint16_t line[SCREEN_WIDTH];

    tft.startWrite();
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            lv_color_t c = color_p[y * w + x];
            line[x] = ((c.ch.red >> 3) << 11) | ((c.ch.green >> 2) << 5) | (c.ch.blue >> 3);
        }
        tft.setAddrWindow(area->x1, area->y1 + y, w, 1);
        tft.pushColors(line, w, true);
    }
    tft.endWrite();

    lv_disp_flush_ready(disp);
}

void Display::readTouch(lv_indev_drv_t *indev, lv_indev_data_t *data) {
    int16_t x, y;
    if (touch.read(x, y)) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PR;
    } else {
        data->state = LV_INDEV_STATE_REL;
    }
}
