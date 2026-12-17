/*
  test_touch - mostra no Monitor Serial as leituras do toque

  Para conferir ou refazer a calibração (TOUCH_X_MIN/MAX e TOUCH_Y_MIN/MAX em
  libraries/tela/config.hpp): toque perto de cada canto da tela e anote os
  valores brutos. A luz do display fica acesa, mas a tela não desenha nada.

  Placa: "ESP32 Dev Module". Monitor Serial: 115200 baud.
*/

#include <Touch.hpp>
#include <config.hpp>

Touch touch(TOUCH_CLK, TOUCH_MOSI, TOUCH_MISO, TOUCH_CS, TOUCH_IRQ);

void setup() {
    Serial.begin(115200);
    Serial.println("\ntest_touch: toque na tela");

    pinMode(21, OUTPUT);
    digitalWrite(21, HIGH);        // luz do display acesa, para ver onde tocar

    touch.begin();
}

void loop() {
    int16_t rx, ry;
    if (touch.readRaw(rx, ry)) {
        int16_t x, y;
        touch.read(x, y);
        Serial.printf("bruto x=%4d y=%4d  ->  pixel x=%3d y=%3d\n", rx, ry, x, y);
    }
    delay(50);
}
