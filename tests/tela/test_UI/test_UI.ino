/*
  test_UI - só a interface (sem Wi-Fi nem cartão SD)

  Para testar telas, botões e o toque da interface do SquareLine (libraries/ui).
  O botão GETIP mostra "Sem servidor", porque o site não roda neste teste.

  Placa: "ESP32 Dev Module". Monitor Serial: 115200 baud.
*/

#include <ui.h>
#include <Display.hpp>

Display display;

void setup() {
    Serial.begin(115200);
    Serial.println("\ntest_UI: so a interface");

    if (!display.begin()) {
        while (true) delay(1000);
    }
    ui_init();
    Serial.println("Interface iniciada.");
}

void loop() {
    display.update();
    delay(5);
}
