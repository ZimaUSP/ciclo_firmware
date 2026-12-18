/**
 * @file  SiteServer.hpp
 *
 * @brief SiteServer Class: serve o site e os CSVs do cartão microSD pelo Wi-Fi
 *
 * @date 12/2026
 *
 * Cartão microSD (FAT32):
 *   /index.html.gz              site compactado (ou /index.html)
 *   /patients.csv               nome,id,normal,resistivo,passivo
 *   /patients/<id>.csv          numero,distancia,rpm,modo,data
 *   /sessions/base-session.csv  tempo,rpm,velocidade,forcaAssistiva,forcaOpositora
 *
 * Só leitura: responde GET para o site e para *.csv em /, /patients e /sessions
 * (nomes só com letras, números, '_' e '-'). Todo o resto recebe 404.
 *
 * Tudo (cartão, Wi-Fi e servidor) roda numa tarefa própria no núcleo 0, então o
 * loop() fica livre para a interface.
 *
 * Wi-Fi: tenta usar as credenciais salvas ao ligar. Sem rede, mantém o rádio
 * disponível para ESP-NOW. O portal CicloTela só abre pelo botão de configuração.
 *
 * LED: azul = iniciando/conectando, verde = no Wi-Fi, ciano = portal aberto,
 * magenta = Wi-Fi desconectado, vermelho = sem cartão.
 */

#ifndef __SITE_SERVER_HPP__
#define __SITE_SERVER_HPP__

#include "Arduino.h"

class SiteServer {
    private:
        static void task(void *param);

    public:
        // Inicia a tarefa do servidor. Não bloqueia.
        void begin();

        // Escreve o endereço do site (ex.: "http://192.168.1.144") ou o estado
        // ("Conectando a Zima...", "Sem cartao SD"). Pode ser chamada de qualquer tarefa.
        static void addressText(char *out, size_t len);

        // Lista os pacientes de /patients.csv
        static unsigned patientList(char *out, size_t len);

        // Recarrega /patients.csv do cartao
        static void reloadPatients();

        // Pede para a tarefa do servidor abrir o portal de configuração.
        static void configureWiFi();

        // Rádio disponível para ESP-NOW, mesmo sem conexão com um roteador.
        static bool radioReady();

        // Cartão: true depois de montado. Quem mais ler ou gravar no cartão
        // (SessionStore) deve usar sdMutex() para não colidir com o site.
        static bool sdReady();
        static SemaphoreHandle_t sdMutex();
};

#endif
