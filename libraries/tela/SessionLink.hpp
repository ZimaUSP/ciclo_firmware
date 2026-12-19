// Comunicacao ESP-NOW entre a tela e o ciclo

#ifndef __SESSION_LINK_HPP__
#define __SESSION_LINK_HPP__

#include "Arduino.h"
#include <stdint.h>

class SessionLink {
    private:
        static void task(void *param);

    public:
        // Inicia a tarefa (núcleo 0). Chamar depois de SiteServer::begin().
        void begin();

        // Paciente das próximas sessões (nome como em patients.csv). "" = nenhum.
        // Se o nome não existir, o paciente é criado na primeira sessão gravada.
        static void setPatient(const char *nome);

        // Pergunta por ESP-NOW se o ciclo está ao alcance (botão GETIP). Não bloqueia.
        static void pingCycle();

        // Resultado do ping (1: respondeu, 0: esperando, -1: sem resposta)
        static int cycleStatus();

        // Enviar comando de iniciar sessao para o ciclo
        static void startSession(uint8_t mode, uint8_t durationMin, uint8_t param);

        // Resultado do inicio da sessao (1: OK, 0: esperando, -1: erro)
        static int startStatus();

        // Enviar comando de cancelar sessao para o ciclo
        static void abortSession();

        // Resultado do cancelamento (1: confirmado, 0: esperando, -1: timeout)
        static int abortStatus();

        // Verdadeiro se o ciclo encerrou a sessao ativa por conta propria (ex.: espasmo)
        static bool remoteAborted();

        // Total de sessoes salvas no cartao SD
        static uint32_t savedSessionsCount();
};

#endif
