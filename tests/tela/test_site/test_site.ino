/*
  test_site - só o site (sem a interface; a luz do display fica apagada)

  Serve o site e os CSVs do cartão microSD pelo Wi-Fi (libraries/tela/SiteServer).
  O endereço aparece no Monitor Serial (115200 baud).

  Wi-Fi: reconecta na última rede usada. Se necessário, conecte à rede CicloTela
  e abra http://192.168.4.1/ para configurar pelo portal.

  Placa: "ESP32 Dev Module".
*/

#include <SiteServer.hpp>

SiteServer site;

void setup() {
    Serial.begin(115200);
    Serial.println("\ntest_site: so o site");

    pinMode(21, OUTPUT);           // luz do display
    digitalWrite(21, LOW);         // apagada: este teste não usa a tela

    site.begin();
}

void loop() {
    delay(500);
}
