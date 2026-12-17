/**
 * @file  config.hpp
 *
 * @brief Pinos e ajustes da placa da tela (E32R28T: ESP32 + display 2,8" + toque + microSD)
 *
 * @date 12/2026
 *
 * Quem usa o quê:
 *   Display ILI9341 -> HSPI (SCK 14, MOSI 13, MISO 12, CS 15, DC 2, luz 21).
 *                      Esses pinos ficam no User_Setup.h do TFT_eSPI (USE_HSPI_PORT).
 *   Cartão microSD  -> VSPI (SCK 18, MISO 19, MOSI 23, CS 5)
 *   Toque XPT2046   -> por software (o VSPI ficou com o cartão SD)
 *   LED RGB         -> acende em nível baixo
 */

#ifndef __TELA_CONFIG_HPP__
#define __TELA_CONFIG_HPP__

// ---------------- Display ----------------
#define SCREEN_WIDTH        320
#define SCREEN_HEIGHT       240
#define SCREEN_ROTATION     1               // paisagem
#define DRAW_BUFFER_LINES   20              // buffer do LVGL: 320 x 20 pixels

// ---------------- Toque (XPT2046) ----------------
#define TOUCH_CLK           25
#define TOUCH_MOSI          32
#define TOUCH_MISO          39
#define TOUCH_CS            33
#define TOUCH_IRQ           36
#define TOUCH_Z_THRESHOLD   400             // pressão mínima para contar como toque

// Calibração: leitura bruta (0-4095) -> pixel. Use o test_touch para conferir.
#define TOUCH_X_MIN         400
#define TOUCH_X_MAX         3550
#define TOUCH_Y_MIN         500
#define TOUCH_Y_MAX         3650

// ---------------- Cartão microSD ----------------
#define SD_SCK              18
#define SD_MISO             19
#define SD_MOSI             23
#define SD_CS               5
#define SD_FREQ             20000000        // 20 MHz

// ---------------- LED RGB (acende em nível baixo) ----------------
#define LED_R               22
#define LED_G               16
#define LED_B               17

// ---------------- Site e Wi-Fi ----------------
#define SITE_HOSTNAME       "ciclo"         // -> http://ciclo.local
#define WIFI_LIST_FILE      "/wifi/redes.csv"   // redes no cartão: ssid,senha
#define WIFI_MAX_NETWORKS   8
#define WIFI_TIMEOUT_MS     20000           // desiste de conectar depois de 20 s

// ---------------- Sessões do ciclo ----------------
// Por enquanto toda sessão recebida vai para este paciente, com esta data.
// Quando a UI tiver a seção de nome/data, ela chama SessionLink::setPatient().
#define SESSION_PATIENT     "test_paciente"
#define SESSION_DATE        "08/12/2026"
#define CYCLE_PING_TIMEOUT_MS 1600          // tempo limite do ping para o ciclo

// Modelo de volta fixa: metros virtuais percorridos por volta completa do pedal
// (2.0f = marcha leve de reabilitacao; 6.0f = padrao classico Monark/ACSM)
#define DIST_PER_REV_M      2.0f

#endif
