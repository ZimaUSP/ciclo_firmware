// Comunicacao ESP-NOW entre o ciclo e a tela

#ifndef __TELA_LINK_HPP__
#define __TELA_LINK_HPP__

#include <stdint.h>
#include <stddef.h>
#include "Memory.hpp"
#include <CicloTelaProtocol.h>

struct TelaSessionCommand {
    uint32_t request_id;
    uint8_t  mode;          // CT_MODE_*
    uint8_t  duration_min;  // 1..60
    uint8_t  param;         // rpm alvo ou nivel
    uint8_t  direction;     // CT_DIRECTION_*
};

// Inicializa o ESP-NOW
bool telaLinkBegin();
void telaLinkPoll(Memory *saved);

// Envia sessoes pendentes para a tela
// Conferir se o comando 'iniciar sessao' foi recebido
bool telaLinkTakeStartCommand(TelaSessionCommand *out);

// Envia confirmacao de inicio da sessao
void telaLinkRespondStart(uint32_t request_id, uint8_t status, uint32_t duration_ms = 0);

// Conferir se o comando de cancelar foi recebido
bool telaLinkAbortRequested();

// Envia confirmacao de cancelamento da sessao
void telaLinkConfirmAbort();

// Finaliza o estado da sessao
void telaLinkFinishSession();

// Pega o ultimo comando para mostrar no LCD
void telaLinkGetLastCommand(char *out, size_t len);

#endif
