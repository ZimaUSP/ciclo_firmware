/*
  main_tela - firmware da tela do cicloergômetro (placa E32R28T)

  Interface no display (libraries/ui, gerada pelo SquareLine Studio) + site e CSVs
  servidos do cartão microSD pelo Wi-Fi (libraries/tela/SiteServer).

  loop() (núcleo 1): só a interface (LVGL).
  SiteServer (núcleo 0): cartão SD, Wi-Fi e servidor, numa tarefa própria.

  Wi-Fi: as redes ficam no cartão, em /wifi/redes.csv (ssid,senha). Na tela
  Configurações, escolha a rede na lista "Wi-Fi" e toque em GETIP: a placa conecta
  e o botão mostra o endereço do site. A última rede usada é reconectada ao ligar.

  Sessões: o ciclo manda cada sessão por ESP-NOW (libraries/tela/SessionLink); a
  tela grava no cartão e confirma. Só então o ciclo apaga a sessão da memória dele.
  Por enquanto paciente e data são fixos (SESSION_PATIENT e SESSION_DATE em
  libraries/tela/config.hpp).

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

    // Lista e cadastro de pacientes no cartao SD
    ui_set_patient_list_provider(SiteServer::patientList);
    ui_set_patient_add_handler(SiteServer::addPatient);

    // Tela Configurações: lista/cadastro de redes, botão GETIP e estado da conexão
    ui_set_wifi_list_provider(SiteServer::networkList);
    ui_set_wifi_add_handler(SiteServer::addNetwork);
    ui_set_wifi_connect_handler(SiteServer::connectTo);
    ui_set_wifi_status_provider(SiteServer::wifiStatus);
    ui_set_ip_text_provider(SiteServer::addressText);
    ui_set_cycle_check(SessionLink::pingCycle, SessionLink::cycleStatus);

    // Controle de sessao por ESP-NOW
    ui_set_session_handlers(SessionLink::startSession,
                            SessionLink::startStatus,
                            SessionLink::abortSession,
                            SessionLink::abortStatus,
                            SessionLink::remoteAborted,
                            SessionLink::savedSessionsCount,
                            SessionLink::setPatient);

    site.begin();
    sessions.begin();                  // recebe as sessões do ciclo por ESP-NOW
    Serial.println("Interface iniciada; o site sobe em segundo plano.");
}

void loop() {
    display.update();
    delay(5);
}
