// ESP32-2432S028 ("Cheap Yellow Display") - ILI9341 320x240
#define ILI9341_2_DRIVER
#define TFT_WIDTH  240
#define TFT_HEIGHT 320
#define TFT_BACKLIGHT_ON HIGH
#define TFT_BL   21
#define TFT_MISO 12
#define TFT_MOSI 13
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST  -1
#define USE_HSPI_PORT          // display no HSPI; o touch usa o VSPI (pinos 25/39/32/33)
// #define LOAD_GLCD   // desligada: o texto é desenhado pelo LVGL, não pelo TFT_eSPI
// #define LOAD_FONT2   // desligada: o texto é desenhado pelo LVGL, não pelo TFT_eSPI
// #define LOAD_FONT4   // desligada: o texto é desenhado pelo LVGL, não pelo TFT_eSPI
// #define LOAD_GFXFF   // desligada: o texto é desenhado pelo LVGL, não pelo TFT_eSPI
// #define SMOOTH_FONT   // desligada: o texto é desenhado pelo LVGL, não pelo TFT_eSPI
#define SPI_FREQUENCY       55000000
#define SPI_READ_FREQUENCY  20000000
