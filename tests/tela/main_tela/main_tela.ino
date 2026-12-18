/*
  main_tela - firmware da tela do cicloergômetro (placa E32R28T)

  Interface no display (libraries/ui, gerada pelo SquareLine Studio) + site e CSVs
  servidos do cartão microSD pelo Wi-Fi (libraries/tela/SiteServer).

  loop() (núcleo 1): só a interface (LVGL).
  SiteServer (núcleo 0): cartão SD, Wi-Fi e servidor, numa tarefa própria.

  Wi-Fi: a placa tenta reconectar usando as credenciais salvas pelo WiFiManager.
  Se necessário, conecte um celular ou computador à rede CicloTela e abra
  http://192.168.4.1/ para configurar. O botão "Configurar Wi-Fi" reabre o portal.
  GETIP verifica o link com o ciclo, e a tela mostra o endereço do site.

  Sessões: o ciclo manda cada sessão por ESP-NOW (libraries/tela/SessionLink); a
  tela grava no cartão e confirma. Só então o ciclo apaga a sessão da memória dele.
  O paciente é associado ao pedido antes do envio. A data ainda é fixa
  (SESSION_DATE em libraries/tela/config.hpp).

  Placa: "ESP32 Dev Module". Monitor Serial: 115200 baud.
  Ferramentas -> Partition Scheme -> "Huge APP (3MB No OTA/1MB SPIFFS)": sem OTA, o
  programa tem 3 MB. O partitions.csv desta pasta fixa o esquema; o menu precisa
  estar em Huge APP para o IDE aceitar programas acima de 1,25 MB.
*/

#include <ui.h>
#include <Display.hpp>
#include <SiteServer.hpp>
#include <SessionLink.hpp>

Display display;
SiteServer site;
SessionLink sessions;

void setup() {
    Serial.begin(115200);
    Serial.println("\nmain_tela: interface + site");

    if (!display.begin()) {
        while (true) delay(1000);
    }
    ui_init();

    // Lista de pacientes do cartao SD
    ui_set_patient_list_provider(SiteServer::patientList);

    // Tela Configurações: portal Wi-Fi, botão GETIP e estado da conexão
    ui_set_wifi_setup_handler(SiteServer::configureWiFi);
    ui_set_wifi_status_provider(SiteServer::wifiStatus);
    ui_set_ip_text_provider(SiteServer::addressText);
    ui_set_cycle_check(SessionLink::pingCycle, SessionLink::cycleStatus);

    // Controle de sessao por ESP-NOW
    ui_set_session_handlers(SessionLink::startSession,
                            SessionLink::startStatus,
                            SessionLink::abortSession,
                            SessionLink::abortStatus,
                            SessionLink::setPatient);
    ui_set_session_recovery(SessionLink::sessionStatus, SessionLink::sessionPatient);

    site.begin();
    sessions.begin();                  // recebe as sessões do ciclo por ESP-NOW
    Serial.println("Interface iniciada; o site sobe em segundo plano.");
}

void loop() {
    display.update();
    delay(5);
}
