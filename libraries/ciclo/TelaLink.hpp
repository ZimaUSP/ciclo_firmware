/**
 * @file  TelaLink.hpp
 *
 * @brief Comunicação ESP-NOW entre a ESP do ciclo e a ESP da tela
 *
 * @date 12/2026
 *
 * Responsabilidades:
 *   - Receber comandos da tela (CT_PING, CT_SESSION_START, CT_SESSION_ABORT)
 *   - Responder confirmações (CT_PONG, CT_SESSION_START_ACK, CT_SESSION_ABORT_ACK)
 *   - Enviar sessões concluídas da Memory (CT_SESSION_DATA) e apagar só com CT_ACK_SAVED
 *   - Manter texto curto do último comando trocado para exibição no LCD 16x2
 *
 * A lógica de sessão em main_ciclo.ino usa apenas esta API, isolando o transporte
 * (hoje ESP-NOW; futuramente Serial TX/RX).
 */

#ifndef __TELA_LINK_HPP__
#define __TELA_LINK_HPP__

#include <stdint.h>
#include <stddef.h>
#include "Memory.hpp"
#include "CicloTelaProtocol.h"

struct TelaSessionCommand {
    uint32_t request_id;
    uint8_t  mode;          // CT_MODE_*
    uint8_t  duration_min;  // 1..60
    uint8_t  param;         // PASSIVO: rpm alvo; RESISTIVO: nível (1..3); NORMAL: 0
};

// Liga o ESP-NOW (se o Wi-Fi já estiver conectado). Seguro chamar mais de uma vez.
bool telaLinkBegin();

// Liga o ESP-NOW, se ainda não ligou, e manda todas as sessões pendentes da Memory.
// Bloqueia ~1,5 s por sessão no pior caso se a tela não responder.
void telaLinkSendPending(Memory *saved);

// Se houver um pedido CT_SESSION_START válido aguardando execução, copia para `out`
// e retorna true. Quem chamar DEVE responder com telaLinkRespondStart() (ou
// telaLinkConfirmAbort() se um abort chegou durante a preparação).
bool telaLinkTakeStartCommand(TelaSessionCommand *out);

// Envia CT_SESSION_START_ACK para `request_id` com `status`:
//   - CT_START_OK: marca sessão como em andamento (retries do mesmo ID recebem OK)
//   - outro status: volta para IDLE (retries do mesmo ID recebem o mesmo erro)
void telaLinkRespondStart(uint32_t request_id, uint8_t status);

// Verdadeiro se chegou um CT_SESSION_ABORT para a sessão atual (ou request_id == 0).
bool telaLinkAbortRequested();

// Envia CT_SESSION_ABORT_ACK (CT_ABORT_STOPPED) após parar o motor e volta para IDLE.
void telaLinkConfirmAbort();

// Marca o fim natural da sessão (volta para IDLE após salvar/enviar os dados).
void telaLinkFinishSession();

// Copia uma descrição curta (<= 16 chars) do último comando/resposta para o LCD.
void telaLinkGetLastCommand(char *out, size_t len);

#endif
