// Protocolo ESP-NOW entre um ciclo e uma tela (broadcast, sem pareamento).

#ifndef __CICLO_TELA_PROTOCOL_H__
#define __CICLO_TELA_PROTOCOL_H__

#include <stdint.h>

#define CT_MAGIC                0x5443  // "CT"
#define CT_VERSION              4
#define CT_MAX_SAMPLES          100     // maximo de amostras por sessao
#define CT_SAMPLES_PER_PACKET   25      // amostras por pacote

#define CT_BEACON_INTERVAL_MS   100
#define CT_CHANNEL_DWELL_MS     250
#define CT_STATUS_INTERVAL_MS   500
#define CT_LINK_TIMEOUT_MS      2000
#define CT_INIT_RETRY_MS        1000

// Tipos de mensagem
#define CT_SESSION_DATA         1       // envia dados da sessao
#define CT_SESSION_ACK          2       // confirma gravacao da sessao
#define CT_PING                 3       // verifica conexao com o ciclo
#define CT_PONG                 4       // resposta do ping
#define CT_SESSION_START        5       // inicia sessao
#define CT_SESSION_START_ACK    6       // resposta do inicio da sessao
#define CT_SESSION_ABORT        7       // cancela sessao
#define CT_SESSION_ABORT_ACK    8       // resposta do cancelamento
#define CT_DISCOVER             9       // anuncio da tela
#define CT_STATUS_REQUEST      10       // consulta do estado do ciclo
#define CT_STATUS              11       // estado da sessao

#define CT_STATE_IDLE           0
#define CT_STATE_PREPARING      1
#define CT_STATE_RUNNING        2

// Modos
#define CT_MODE_NORMAL          0
#define CT_MODE_RESISTIVO       1
#define CT_MODE_PASSIVO         2

// Sentido da sessao, relativo ao padrao de cada modo
#define CT_DIRECTION_DEFAULT    0
#define CT_DIRECTION_REVERSE    1

// Respostas do ACK da sessao
#define CT_ACK_SAVED            0       // sessao salva no cartao
#define CT_ACK_NO_PATIENT       1       // nenhum paciente selecionado
#define CT_ACK_SD_ERROR         2       // erro ao gravar no cartao

// Respostas do inicio da sessao
#define CT_START_OK             0       // sessao iniciada
#define CT_START_BUSY           1       // ciclo ocupado
#define CT_START_INVALID        2       // parametros invalidos
#define CT_START_CAL_FAILED     3       // falha na calibracao

// Respostas do cancelamento
#define CT_ABORT_STOPPED        0       // sessao parada
#define CT_ABORT_IDLE           1       // nenhuma sessao ativa

typedef struct __attribute__((packed)) {
    uint16_t magic;                     // CT_MAGIC
    uint8_t  version;                   // CT_VERSION
    uint8_t  type;                      // CT_*
} CtHeader;

typedef struct __attribute__((packed)) {
    int32_t tempo_ms;                   // tempo em ms
    float   valor;                      // rpm ou torque
} CtSample;

typedef struct __attribute__((packed)) {
    uint16_t magic;                     // CT_MAGIC
    uint8_t  version;                   // CT_VERSION
    uint8_t  type;                      // CT_SESSION_DATA
    uint32_t session_id;                // id da sessao
    uint32_t request_id;                // pedido original; 0 para dados antigos
    uint8_t  mode;                      // CT_MODE_*
    uint8_t  total;                     // total de amostras
    uint8_t  offset;                    // indice inicial do pacote
    uint8_t  count;                     // amostras no pacote
    CtSample samples[CT_SAMPLES_PER_PACKET];
} CtSessionData;                        // 216 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_ACK
    uint32_t session_id;
    uint32_t request_id;
    uint8_t  mode;
    uint8_t  status;                    // CT_ACK_*
} CtSessionAck;                         // 14 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_PING ou CT_PONG
} CtPing;                               // 4 bytes

typedef struct __attribute__((packed)) {
    CtHeader header;
    uint32_t request_id;
    uint32_t remaining_ms;
    uint8_t state;
    uint8_t mode;
    uint8_t direction;
    uint8_t duration_min;
} CtStatus;

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_START
    uint32_t request_id;                // id do pedido
    uint8_t  mode;                      // CT_MODE_*
    uint8_t  duration_min;              // duracao em minutos
    uint8_t  param;                     // rpm alvo ou nivel
    uint8_t  direction;                 // CT_DIRECTION_*
} CtSessionStart;                       // 12 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_START_ACK
    uint32_t request_id;                // id do pedido
    uint8_t  status;                    // CT_START_*
} CtSessionStartAck;                    // 9 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_ABORT
    uint32_t request_id;                // id da sessao ou 0 para qualquer
} CtSessionAbort;                       // 8 bytes

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  version;
    uint8_t  type;                      // CT_SESSION_ABORT_ACK
    uint32_t request_id;                // id do pedido recebido
    uint8_t  status;                    // CT_ABORT_*
} CtSessionAbortAck;                    // 9 bytes

#endif
