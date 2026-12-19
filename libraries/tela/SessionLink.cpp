/**
 * @file  SessionLink.cpp
 *
 * @brief SessionLink Class: comunicação ESP-NOW entre a tela e a ESP do ciclo
 *
 * @date 12/2026
 */

#include "SessionLink.hpp"
#include "SessionStore.hpp"
#include "SiteServer.hpp"
#include "CicloTelaProtocol.h"
#include "config.hpp"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_system.h>

#define PING_RETRY_MS       500
#define PING_MAX_ATTEMPTS   3

#define START_RETRY_MS      500
#define START_MAX_ATTEMPTS  4
#define START_TIMEOUT_MS    2500    // tempo limite para iniciar sessao

#define ABORT_RETRY_MS      400
#define ABORT_MAX_ATTEMPTS  4
#define ABORT_TIMEOUT_MS    1800

struct Packet {
    uint8_t mac[6];
    CtSessionData data;
};

static QueueHandle_t packets;
static char patient[64] = SESSION_PATIENT;
static portMUX_TYPE patientMux = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE cmdMux = portMUX_INITIALIZER_UNLOCKED;

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static volatile bool espnowReady = false;

// Estado do ping
static int pingState = -1;                  // 0 = esperando, 1 = respondeu, -1 = falha/idle
static uint32_t pingStartedAt = 0;
static uint32_t pingNextSendAt = 0;
static uint8_t pingAttempts = 0;

// Estado de inicio da sessao
static uint32_t nextRequestId = 0;
static uint32_t activeSessionRequestId = 0;
static int startState = -1;                 // 0 = esperando, 1 = OK, -1 = falha/idle
static CtSessionStart startPacket = {};
static uint32_t startStartedAt = 0;
static uint32_t startNextSendAt = 0;
static uint8_t startAttempts = 0;

// Estado de cancelamento da sessao
static int abortState = -1;                 // 0 = esperando, 1 = confirmado, -1 = falha/idle
static bool remoteAbortedFlag = false;
static CtSessionAbort abortPacket = {};
static uint32_t abortStartedAt = 0;
static uint32_t abortNextSendAt = 0;
static uint8_t abortAttempts = 0;

// Total de sessoes gravadas no cartao
static volatile uint32_t savedCount = 0;

static uint32_t generateRequestId() {
    if (nextRequestId == 0) {
        nextRequestId = esp_random();
        if (nextRequestId == 0) nextRequestId = 1;
    } else {
        nextRequestId++;
        if (nextRequestId == 0) nextRequestId = 1;
    }
    return nextRequestId;
}

void SessionLink::setPatient(const char *nome) {
    portENTER_CRITICAL(&patientMux);
    strlcpy(patient, nome ? nome : "", sizeof(patient));
    portEXIT_CRITICAL(&patientMux);
}

void SessionLink::pingCycle() {
    uint32_t now = millis();
    portENTER_CRITICAL(&cmdMux);
    pingState = 0;
    pingStartedAt = now;
    pingNextSendAt = 0;                     // envia na hora
    pingAttempts = 0;
    portEXIT_CRITICAL(&cmdMux);
}

int SessionLink::cycleStatus() {
    uint32_t now = millis();
    int st;
    portENTER_CRITICAL(&cmdMux);
    if (pingState == 0 && (now - pingStartedAt >= CYCLE_PING_TIMEOUT_MS)) {
        pingState = -1;
    }
    st = pingState;
    portEXIT_CRITICAL(&cmdMux);
    return st;
}

void SessionLink::startSession(uint8_t mode, uint8_t durationMin, uint8_t param) {
    uint32_t now = millis();
    portENTER_CRITICAL(&cmdMux);
    if (WiFi.status() != WL_CONNECTED) {
        startState = -1;
        portEXIT_CRITICAL(&cmdMux);
        Serial.println("ESP-NOW: startSession falhou (Wi-Fi desconectado)");
        return;
    }
    uint32_t reqId = generateRequestId();
    startPacket.magic = CT_MAGIC;
    startPacket.version = CT_VERSION;
    startPacket.type = CT_SESSION_START;
    startPacket.request_id = reqId;
    startPacket.mode = mode;
    startPacket.duration_min = durationMin;
    startPacket.param = param;
    startState = 0;
    remoteAbortedFlag = false;
    startStartedAt = now;
    startNextSendAt = 0;                    // envia na hora
    startAttempts = 0;
    portEXIT_CRITICAL(&cmdMux);
    Serial.printf("ESP-NOW: iniciando sessao id=%lu mode=%u dur=%u param=%u\n",
                  (unsigned long)reqId, (unsigned)mode, (unsigned)durationMin, (unsigned)param);
}

int SessionLink::startStatus() {
    uint32_t now = millis();
    int st;
    portENTER_CRITICAL(&cmdMux);
    if (startState == 0 && (now - startStartedAt >= START_TIMEOUT_MS)) {
        startState = -1;
    }
    st = startState;
    portEXIT_CRITICAL(&cmdMux);
    return st;
}

void SessionLink::abortSession() {
    uint32_t now = millis();
    portENTER_CRITICAL(&cmdMux);
    if (WiFi.status() != WL_CONNECTED) {
        abortState = -1;
        activeSessionRequestId = 0;
        portEXIT_CRITICAL(&cmdMux);
        Serial.println("ESP-NOW: abortSession falhou (Wi-Fi desconectado)");
        return;
    }
    abortPacket.magic = CT_MAGIC;
    abortPacket.version = CT_VERSION;
    abortPacket.type = CT_SESSION_ABORT;
    abortPacket.request_id = activeSessionRequestId;
    abortState = 0;
    abortStartedAt = now;
    abortNextSendAt = 0;                    // envia na hora
    abortAttempts = 0;
    portEXIT_CRITICAL(&cmdMux);
    Serial.printf("ESP-NOW: abortando sessao id=%lu\n", (unsigned long)abortPacket.request_id);
}

int SessionLink::abortStatus() {
    uint32_t now = millis();
    int st;
    portENTER_CRITICAL(&cmdMux);
    if (abortState == 0 && (now - abortStartedAt >= ABORT_TIMEOUT_MS)) {
        abortState = -1;
        activeSessionRequestId = 0;
    }
    st = abortState;
    portEXIT_CRITICAL(&cmdMux);
    return st;
}

bool SessionLink::remoteAborted() {
    portENTER_CRITICAL(&cmdMux);
    bool aborted = remoteAbortedFlag;
    remoteAbortedFlag = false;
    portEXIT_CRITICAL(&cmdMux);
    return aborted;
}

uint32_t SessionLink::savedSessionsCount() {
    return savedCount;
}

// Recebe mensagens do ciclo por ESP-NOW
static void onReceive(const uint8_t *mac, const uint8_t *data, int len) {
    if (len < (int)sizeof(CtHeader)) return;
    const CtHeader *h = (const CtHeader *)data;
    if (h->magic != CT_MAGIC || h->version != CT_VERSION) return;

    switch (h->type) {
        case CT_PONG:
            if (len == (int)sizeof(CtPing)) {
                portENTER_CRITICAL(&cmdMux);
                if (pingState == 0) pingState = 1;
                portEXIT_CRITICAL(&cmdMux);
            }
            return;

        case CT_SESSION_START_ACK:
            if (len == (int)sizeof(CtSessionStartAck)) {
                const CtSessionStartAck *a = (const CtSessionStartAck *)data;
                portENTER_CRITICAL(&cmdMux);
                if (startState == 0 && a->request_id == startPacket.request_id) {
                    if (a->status == CT_START_OK) {
                        startState = 1;
                        activeSessionRequestId = a->request_id;
                    } else {
                        startState = -1;
                    }
                }
                portEXIT_CRITICAL(&cmdMux);
                Serial.printf("ESP-NOW: START_ACK id=%lu status=%u\n",
                              (unsigned long)a->request_id, (unsigned)a->status);
            }
            return;

        case CT_SESSION_ABORT_ACK:
            if (len == (int)sizeof(CtSessionAbortAck)) {
                const CtSessionAbortAck *a = (const CtSessionAbortAck *)data;
                portENTER_CRITICAL(&cmdMux);
                if (abortState == 0 &&
                    (a->request_id == abortPacket.request_id || abortPacket.request_id == 0)) {
                    abortState = 1;
                    activeSessionRequestId = 0;
                } else if (activeSessionRequestId != 0 && a->request_id == activeSessionRequestId) {
                    remoteAbortedFlag = true;
                    activeSessionRequestId = 0;
                }
                portEXIT_CRITICAL(&cmdMux);
                Serial.printf("ESP-NOW: ABORT_ACK id=%lu status=%u\n",
                              (unsigned long)a->request_id, (unsigned)a->status);
            }
            return;

        case CT_SESSION_DATA:
            if (len == (int)sizeof(CtSessionData)) {
                Packet p;
                memcpy(p.mac, mac, 6);
                memcpy(&p.data, data, sizeof(CtSessionData));
                xQueueSend(packets, &p, 0);
            }
            return;

        default:
            return;
    }
}

static void sendAck(const uint8_t *mac, uint32_t sessionId, uint8_t mode, uint8_t status) {
    if (!esp_now_is_peer_exist(mac)) {
        esp_now_peer_info_t peer = {};
        memcpy(peer.peer_addr, mac, 6);
        peer.channel = 0;                     // canal atual (o da rede Wi-Fi)
        peer.encrypt = false;
        esp_now_add_peer(&peer);
    }
    CtSessionAck ack = {CT_MAGIC, CT_VERSION, CT_SESSION_ACK, sessionId, mode, status};
    esp_now_send(mac, (const uint8_t *)&ack, sizeof(ack));
}

// Grava a sessão completa. Retorna o status para o ciclo.
static uint8_t saveSession(SessionStore &store, uint8_t mode, const CtSample *s, int total) {
    char nome[64];
    portENTER_CRITICAL(&patientMux);
    strlcpy(nome, patient, sizeof(nome));
    portEXIT_CRITICAL(&patientMux);
    if (nome[0] == '\0') return CT_ACK_NO_PATIENT;

    static SessionRow rows[CT_MAX_SAMPLES];
    float rpmSum = 0;
    for (int i = 0; i < total; i++) {
        rows[i] = {s[i].tempo_ms / 60000.0f, 0, 0, 0, 0};
        if (mode == CT_MODE_RESISTIVO) {
            rows[i].forcaOpositora = s[i].valor;
        } else {
            rows[i].rpm = s[i].valor;
            rows[i].velocidade = s[i].valor * DIST_PER_REV_M * 0.06f; // km/h
            rpmSum += s[i].valor;
        }
    }
    float rpmMedio = (mode == CT_MODE_RESISTIVO || total <= 0) ? 0.0f : (rpmSum / total);
    float duracaoMin = (total > 0) ? (s[total - 1].tempo_ms / 60000.0f) : 0.0f;
    float distanciaKm = (mode == CT_MODE_RESISTIVO) ? 0.0f : ((rpmMedio * duracaoMin * DIST_PER_REV_M) / 1000.0f);

    const char *modo = mode == CT_MODE_NORMAL ? "Normal" : mode == CT_MODE_RESISTIVO ? "Resistivo" : "Passivo";
    const char *data = SESSION_DATE;              // por enquanto fixa (config.hpp)

    char id[8];
    int numero;
    if (!store.save(nome, modo, data, distanciaKm, rpmMedio,
                    rows, total, id, &numero)) {
        return CT_ACK_SD_ERROR;
    }
    Serial.printf("Sessao recebida do ciclo: %s, %s -> sessions/%s_%d.csv\n", nome, modo, id, numero);
    return CT_ACK_SAVED;
}

// Envia comandos pendentes para o ciclo
static void processOutgoing(bool &bootAbortSent) {
    if (!espnowReady || WiFi.status() != WL_CONNECTED) return;
    uint32_t now = millis();

    // Cancela qualquer sessao ativa no ciclo ao ligar a tela
    if (!bootAbortSent) {
        bool userAlreadyStarted = false;
        portENTER_CRITICAL(&cmdMux);
        userAlreadyStarted = (startState == 0 || activeSessionRequestId != 0);
        portEXIT_CRITICAL(&cmdMux);
        bootAbortSent = true;
        if (!userAlreadyStarted) {
            CtSessionAbort bootAbort = {CT_MAGIC, CT_VERSION, CT_SESSION_ABORT, 0};
            esp_now_send(BROADCAST, (const uint8_t *)&bootAbort, sizeof(bootAbort));
            vTaskDelay(pdMS_TO_TICKS(80));
            esp_now_send(BROADCAST, (const uint8_t *)&bootAbort, sizeof(bootAbort));
            Serial.println("ESP-NOW: CT_SESSION_ABORT de boot (id=0) enviado");
        }
    }

    // Ping para o ciclo
    bool doPing = false;
    portENTER_CRITICAL(&cmdMux);
    if (pingState == 0) {
        if (now - pingStartedAt >= CYCLE_PING_TIMEOUT_MS) {
            pingState = -1;
        } else if (pingAttempts < PING_MAX_ATTEMPTS && (pingNextSendAt == 0 || (int32_t)(now - pingNextSendAt) >= 0)) {
            pingAttempts++;
            pingNextSendAt = now + PING_RETRY_MS;
            doPing = true;
        }
    }
    portEXIT_CRITICAL(&cmdMux);
    if (doPing) {
        CtPing ping = {CT_MAGIC, CT_VERSION, CT_PING};
        esp_now_send(BROADCAST, (const uint8_t *)&ping, sizeof(ping));
    }

    // Iniciar sessao
    bool doStart = false;
    CtSessionStart startCopy = {};
    portENTER_CRITICAL(&cmdMux);
    if (startState == 0) {
        if (now - startStartedAt >= START_TIMEOUT_MS) {
            startState = -1;
        } else if (startAttempts < START_MAX_ATTEMPTS && (startNextSendAt == 0 || (int32_t)(now - startNextSendAt) >= 0)) {
            startAttempts++;
            startNextSendAt = now + START_RETRY_MS;
            startCopy = startPacket;
            doStart = true;
        }
    }
    portEXIT_CRITICAL(&cmdMux);
    if (doStart) {
        esp_now_send(BROADCAST, (const uint8_t *)&startCopy, sizeof(startCopy));
    }

    // Cancelar sessao
    bool doAbort = false;
    CtSessionAbort abortCopy = {};
    portENTER_CRITICAL(&cmdMux);
    if (abortState == 0) {
        if (now - abortStartedAt >= ABORT_TIMEOUT_MS) {
            abortState = -1;
            activeSessionRequestId = 0;
        } else if (abortAttempts < ABORT_MAX_ATTEMPTS && (abortNextSendAt == 0 || (int32_t)(now - abortNextSendAt) >= 0)) {
            abortAttempts++;
            abortNextSendAt = now + ABORT_RETRY_MS;
            abortCopy = abortPacket;
            doAbort = true;
        }
    }
    portEXIT_CRITICAL(&cmdMux);
    if (doAbort) {
        esp_now_send(BROADCAST, (const uint8_t *)&abortCopy, sizeof(abortCopy));
    }
}

void SessionLink::task(void *param) {
    (void)param;
    // Espera o Wi-Fi (o ESP-NOW usa o mesmo rádio) e o cartão
    while (WiFi.getMode() == WIFI_OFF || !SiteServer::sdReady()) vTaskDelay(pdMS_TO_TICKS(200));
    if (esp_now_init() != ESP_OK) {
        Serial.println("ESP-NOW: falha ao iniciar");
        vTaskDelete(NULL);
    }
    esp_now_register_recv_cb(onReceive);
    esp_now_peer_info_t peer = {};                  // broadcast
    memcpy(peer.peer_addr, BROADCAST, 6);
    peer.channel = 0;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
    espnowReady = true;

    SessionStore store("", SiteServer::sdMutex());
    store.recover();
    SiteServer::reloadPatients();
    Serial.println("ESP-NOW: pronto para comandos e sessoes do ciclo");

    // Sessão sendo montada
    static CtSample samples[CT_MAX_SAMPLES];
    uint32_t currentId = 0xFFFFFFFF;
    uint8_t currentMode = 0xFF;
    uint8_t received[CT_MAX_SAMPLES];
    // Última sessão gravada de cada modo: um reenvio dela só recebe a confirmação de novo
    uint32_t lastSaved[3] = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};
    bool bootAbortSent = false;

    Packet p;
    for (;;) {
        processOutgoing(bootAbortSent);

        if (xQueueReceive(packets, &p, pdMS_TO_TICKS(25)) != pdTRUE) continue;
        const CtSessionData &d = p.data;
        if (d.mode > CT_MODE_PASSIVO || d.total == 0 || d.total > CT_MAX_SAMPLES ||
            d.count > CT_SAMPLES_PER_PACKET || d.offset + d.count > d.total) continue;

        if (lastSaved[d.mode] == d.session_id) {
            if (d.offset + d.count == d.total) sendAck(p.mac, d.session_id, d.mode, CT_ACK_SAVED);
            continue;
        }
        if (d.session_id != currentId || d.mode != currentMode) {
            currentId = d.session_id;
            currentMode = d.mode;
            memset(received, 0, sizeof(received));
        }
        memcpy(&samples[d.offset], d.samples, d.count * sizeof(CtSample));
        memset(&received[d.offset], 1, d.count);

        bool complete = true;
        for (int i = 0; i < d.total; i++) if (!received[i]) { complete = false; break; }
        if (!complete) continue;

        uint8_t status = saveSession(store, d.mode, samples, d.total);
        if (status == CT_ACK_SAVED) {
            lastSaved[d.mode] = d.session_id;
            savedCount = savedCount + 1;
            portENTER_CRITICAL(&cmdMux);
            activeSessionRequestId = 0;
            portEXIT_CRITICAL(&cmdMux);
            SiteServer::reloadPatients();
        }
        sendAck(p.mac, d.session_id, d.mode, status);
        currentId = 0xFFFFFFFF;                     // a próxima sessão começa do zero
    }
}

void SessionLink::begin() {
    packets = xQueueCreate(8, sizeof(Packet));
    xTaskCreatePinnedToCore(task, "sessionLink", 6144, NULL, 1, NULL, 0);
}
