/**
 * @file  CicloTelaProtocol.h
 *
 * @brief Mensagens ESP-NOW entre a ESP do ciclo e a ESP da tela
 *
 * @date 12/2026
 *
 * ESTE ARQUIVO É IGUAL NOS DOIS PROJETOS:
 *   ciclo_firmware/libraries/ciclo/CicloTelaProtocol.h
 *   tela_firmware/libraries/tela/CicloTelaProtocol.h
 * Mudou aqui, copie para o outro e grave as duas placas.
 *
 * Fluxo de uma sessão:
 *   1. A tela envia CT_SESSION_START (request_id + modo + tempo + parâmetro).
 *   2. O ciclo valida, prepara o modo (inclui calibração de zero no resistivo)
 *      e responde CT_SESSION_START_ACK (OK, BUSY, INVALID ou CAL_FAILED).
 *   3. Só com CT_START_OK a tela abre a tela de andamento da sessão.
 *   4. Se o operador clicar em Finalizar (ou a tela reiniciar no boot com
 *      request_id = 0), a tela envia CT_SESSION_ABORT. O ciclo para o motor
 *      sem salvar na memória e responde CT_SESSION_ABORT_ACK.
 *   5. Quando a sessão termina naturalmente, o ciclo grava na memória dele e
 *      manda em pacotes CT_SESSION_DATA (até CT_SAMPLES_PER_PACKET cada).
 *   6. A tela junta os pacotes, grava no cartão e responde CT_SESSION_ACK.
 *   7. Só com CT_ACK_SAVED o ciclo apaga a sessão da memória dele.
 */

#ifndef __CICLO_TELA_PROTOCOL_H__
#define __CICLO_TELA_PROTOCOL_H__

#include <stdint.h>

#define CT_MAGIC                0x5443  // "CT"
#define CT_VERSION              2
#define CT_MAX_SAMPLES          100     // o ciclo grava ~100 pontos por sessão
#define CT_SAMPLES_PER_PACKET   25      // 25 x 8 bytes + cabeçalho < 250 bytes (limite do ESP-NOW)

// Tipos de mensagem
#define CT_SESSION_DATA         1       // ciclo -> tela: amostras da sessão concluída
#define CT_SESSION_ACK          2       // tela -> ciclo: confirmação de gravação no SD
#define CT_PING                 3       // tela -> ciclo: "o ciclo está aí?" (botão GETIP)
#define CT_PONG                 4       // ciclo -> tela: resposta ao ping
#define CT_SESSION_START        5       // tela -> ciclo: iniciar sessão com parâmetros
#define CT_SESSION_START_ACK    6       // ciclo -> tela: confirmação/recusa de início
#define CT_SESSION_ABORT        7       // tela -> ciclo: cancelar sessão sem salvar (id=0: qualquer)
#define CT_SESSION_ABORT_ACK    8       // ciclo -> tela: confirmação de parada/cancelamento

// Modos
#define CT_MODE_NORMAL          0
#define CT_MODE_RESISTIVO       1
#define CT_MODE_PASSIVO         2

// Respostas da tela (CT_SESSION_ACK)
#define CT_ACK_SAVED            0       // gravada no cartão: o ciclo pode apagar
#define CT_ACK_NO_PATIENT       1       // nenhum paciente escolhido na tela
#define CT_ACK_SD_ERROR         2       // não conseguiu gravar no cartão

// Respostas do ciclo para CT_SESSION_START (CT_SESSION_START_ACK)
#define CT_START_OK             0       // sessão aceita e iniciada
#define CT_START_BUSY           1       // ciclo já está em sessão ou preparando outra
#define CT_START_INVALID        2       // parâmetros fora da faixa ou modo desativado
#define CT_START_CAL_FAILED     3       // resistivo: falha na calibração de zero

// Respostas do ciclo para CT_SESSION_ABORT (CT_SESSION_ABORT_ACK)
#define CT_ABORT_STOPPED        0       // sessão em andamento foi parada e descartada
#define CT_ABORT_IDLE           1       // ciclo já estava em espera (nenhuma sessão ativa)

typedef struct __attribute__((packed)) {
    uint16_t magic;                     // CT_MAGIC
    uint8_t  version;                   // CT_VERSION
    uint8_t  type;                      // CT_*
} CtHeader;

typedef struct __attribute__((packed)) {
    int32_t tempo_ms;                   // tempo da amostra, em ms
    float   valor;                      // normal e passivo: rpm; resistivo: torque
} CtSample;

typedef struct __attribute__((packed)) {
    uint16_t magic;                     // CT_MAGIC
    uint8_t  version;                   // CT_VERSION
    uint8_t  type;                      // CT_SESSION_DATA
    uint32_t session_id;                // número da sessão na memória do ciclo (por modo)
    uint8_t  mode;                      // CT_MODE_*
    uint8_t  total;                     // amostras na sessão inteira (<= CT_MAX_SAMPLES)
    uint8_t  offset;                    // índice da primeira amostra deste pacote
    uint8_t  count;                     // amostras neste pacote (<= CT_SAMPLES_PER_PACKET)
    CtSample samples[CT_SAMPLES_PER_PACKET];
} CtSessionData;                        // 212 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_ACK
    uint32_t session_id;
    uint8_t  mode;
    uint8_t  status;                    // CT_ACK_*
} CtSessionAck;                         // 10 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_PING ou CT_PONG
} CtPing;                               // 4 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_START
    uint32_t request_id;                // token único do pedido (idempotência em retries)
    uint8_t  mode;                      // CT_MODE_*
    uint8_t  duration_min;              // duração em minutos (1..60)
    uint8_t  param;                     // PASSIVO: rpm alvo (15..60); RESISTIVO: nível (1..3); NORMAL: 0
} CtSessionStart;                       // 11 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_START_ACK
    uint32_t request_id;                // mesmo request_id do pedido
    uint8_t  status;                    // CT_START_*
} CtSessionStartAck;                    // 9 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_ABORT
    uint32_t request_id;                // request_id da sessão atual, ou 0 = abortar qualquer sessão
} CtSessionAbort;                       // 8 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_ABORT_ACK
    uint32_t request_id;                // mesmo request_id recebido no abort
    uint8_t  status;                    // CT_ABORT_*
} CtSessionAbortAck;                    // 9 bytes

#endif
