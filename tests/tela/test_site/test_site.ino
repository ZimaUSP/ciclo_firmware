/*
  test_site - só o site (sem a interface; a luz do display fica apagada)

  Serve o site e os CSVs do cartão microSD pelo Wi-Fi (libraries/tela/SiteServer).
  O endereço aparece no Monitor Serial (115200 baud).

  Wi-Fi: reconecta na última rede usada. Se não houver, como aqui não há tela para
  escolher, conecta na primeira rede de /wifi/redes.csv.

  Placa: "ESP32 Dev Module".
*/

#include <SiteServer.hpp>

SiteServer site;
bool chosen = false;

void setup() {
    Serial.begin(115200);
    Serial.println("\ntest_site: so o site");

    pinMode(21, OUTPUT);           // luz do display
    digitalWrite(21, LOW);         // apagada: este teste não usa a tela

    site.begin();
}

void loop() {
    // O servidor roda na própria tarefa (núcleo 0). Aqui só escolhemos a rede,
    // uma vez, se o SiteServer estiver esperando uma escolha.
    if (!chosen) {
        char names[256], status[48];
        if (SiteServer::networkList(names, sizeof(names)) != 0) {
            chosen = true;
            SiteServer::addressText(status, sizeof(status));
            if (strncmp(status, "Escolha", 7) == 0 && names[0] != '\0') {
                char *end = strchr(names, '\n');
                if (end) *end = '\0';
                SiteServer::connectTo(names);
            }
        }
    }
    delay(500);
}
