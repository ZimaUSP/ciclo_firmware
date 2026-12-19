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
 *   /wifi/redes.csv             ssid,senha   (redes Wi-Fi; não é servido pelo site)
 *
 * Só leitura: responde GET para o site e para *.csv em /, /patients e /sessions
 * (nomes só com letras, números, '_' e '-'). Todo o resto recebe 404.
 *
 * Tudo (cartão, Wi-Fi e servidor) roda numa tarefa própria no núcleo 0, então o
 * loop() fica livre para a interface.
 *
 * Wi-Fi: as redes vêm de /wifi/redes.csv. A tela Configurações mostra a lista e o
 * botão GETIP chama connectTo() com a rede escolhida. A última rede usada fica
 * salva na placa e é reconectada sozinha ao ligar.
 *
 * LED: azul = iniciando/conectando, verde = no Wi-Fi, ciano = esperando escolher a
 * rede, magenta = falha no Wi-Fi ou sem redes no cartão, vermelho = sem cartão.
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

        // Escreve os nomes das redes do cartão, um por linha. Retorna um número que
        // muda quando a lista muda (0 = ainda não carregada). Qualquer tarefa.
        static unsigned networkList(char *out, size_t len);

        // Lista os pacientes de /patients.csv
        static unsigned patientList(char *out, size_t len);

        // Recarrega /patients.csv do cartao
        static void reloadPatients();

        // Adiciona um paciente em /patients.csv e cria /patients/<id>.csv.
        // Retorno: 1 = criado, 0 = já existe, -1 = erro / sem cartão SD.
        static int addPatient(const char *nome);

        // Adiciona (ou atualiza a senha de) uma rede Wi-Fi em /wifi/redes.csv.
        // Retorno: 1 = adicionada, 2 = senha atualizada, -1 = erro / sem SD, -2 = limite atingido.
        static int addNetwork(const char *ssid, const char *pass);

        // Pede para conectar na rede (precisa estar em /wifi/redes.csv)
        static void connectTo(const char *ssid);

        // Estado do Wi-Fi (1: conectado, 0: conectando, -1: falha)
        static int wifiStatus();

        // Cartão: true depois de montado. Quem mais ler ou gravar no cartão
        // (SessionStore) deve usar sdMutex() para não colidir com o site.
        static bool sdReady();
        static SemaphoreHandle_t sdMutex();
};

#endif
