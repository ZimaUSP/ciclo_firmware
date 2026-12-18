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
#include "config.hpp"
#include <esp_now.h>
#include <esp_system.h>
#include <atomic>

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
static char patient[64] = "";
static portMUX_TYPE patientMux = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE cmdMux = portMUX_INITIALIZER_UNLOCKED;

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static std::atomic<bool> espnowReady{false};

static bool radioReady() {
    return espnowReady && SiteServer::radioReady();
}

// Estado do ping
static int pingState = -1;                  // 0 = esperando, 1 = respondeu, -1 = falha/idle
static uint32_t pingStartedAt = 0;
static uint32_t pingNextSendAt = 0;
static uint8_t pingAttempts = 0;

// Estado de inicio da sessao
static uint32_t nextRequestId = 0;
static uint32_t activeSessionRequestId = 0;
static CtStatus lastStatus = {};
static uint32_t lastStatusAt = 0;
static bool statusReceived = false;
static uint32_t discardedRequestId = 0;
static int startState = -1;                 // 0 = esperando, 1 = OK, -1 = falha/idle
static CtSessionStart startPacket = {};
static uint32_t startStartedAt = 0;
static uint32_t startNextSendAt = 0;
static uint8_t startAttempts = 0;

// Estado de cancelamento da sessao
static int abortState = -1;                 // 0 = esperando, 1 = confirmado, -1 = falha/idle
static CtSessionAbort abortPacket = {};
static uint32_t abortStartedAt = 0;
static uint32_t abortNextSendAt = 0;
static uint8_t abortAttempts = 0;

// Total de sessoes gravadas no cartao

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

bool SessionLink::sessionStatus(CtStatus *status) {
    if (!radioReady()) return false;
    portENTER_CRITICAL(&cmdMux);
    *status = lastStatus;
    uint32_t age = millis() - lastStatusAt;
    bool current = statusReceived && age <= CT_LINK_TIMEOUT_MS;
    portEXIT_CRITICAL(&cmdMux);
    status->remaining_ms = status->remaining_ms > age ? status->remaining_ms - age : 0;
    return current;
}

bool SessionLink::configureWiFi() {
    portENTER_CRITICAL(&cmdMux);
    bool busy = startState == 0 || abortState == 0 || activeSessionRequestId != 0;
    portEXIT_CRITICAL(&cmdMux);
    if (busy) return false;
    SiteServer::configureWiFi();
    return true;
}

void SessionLink::sessionPatient(uint32_t id, char *out, size_t len) {
    SessionStore store("", SiteServer::sdMutex());
    strlcpy(out, store.patientFor(id).c_str(), len);
}

void SessionLink::startSession(uint8_t mode, uint8_t durationMin, uint8_t param, bool reverse) {
    const bool ready = radioReady();
    portENTER_CRITICAL(&cmdMux);
    if (!ready || !statusReceived || millis() - lastStatusAt > CT_LINK_TIMEOUT_MS ||
        lastStatus.state != CT_STATE_IDLE || activeSessionRequestId != 0) {
        startState = -1;
        portEXIT_CRITICAL(&cmdMux);
        Serial.println("ESP-NOW: ciclo ocupado ou sem estado confirmado");
        return;
    }
    uint32_t reqId = generateRequestId();
    portEXIT_CRITICAL(&cmdMux);

    char name[64];
    portENTER_CRITICAL(&patientMux);
    strlcpy(name, patient, sizeof(name));
    portEXIT_CRITICAL(&patientMux);
    SessionStore store("", SiteServer::sdMutex());
    if (!store.rememberPatient(reqId, name)) {
        portENTER_CRITICAL(&cmdMux);
        startState = -1;
        portEXIT_CRITICAL(&cmdMux);
        return;
    }

    portENTER_CRITICAL(&cmdMux);
    startPacket.magic = CT_MAGIC;
    startPacket.version = CT_VERSION;
    startPacket.type = CT_SESSION_START;
    startPacket.request_id = reqId;
    startPacket.mode = mode;
    startPacket.duration_min = durationMin;
    startPacket.param = param;
    startPacket.direction = reverse ? CT_DIRECTION_REVERSE : CT_DIRECTION_DEFAULT;
    startState = 0;
    startStartedAt = millis();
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
    const bool ready = radioReady();
    portENTER_CRITICAL(&cmdMux);
    if (!ready || activeSessionRequestId == 0) {
        abortState = -1;
        portEXIT_CRITICAL(&cmdMux);
        Serial.println("ESP-NOW: abortSession falhou (radio ou sessao indisponivel)");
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
    }
    st = abortState;
    portEXIT_CRITICAL(&cmdMux);
    return st;
}

// Recebe mensagens do ciclo por ESP-NOW
static void onReceive(const uint8_t *mac, const uint8_t *data, int len) {
    if (len < (int)sizeof(CtHeader)) return;
    const CtHeader *h = (const CtHeader *)data;
    if (h->magic != CT_MAGIC || h->version != CT_VERSION) return;

    switch (h->type) {
        case CT_STATUS:
            if (len == sizeof(CtStatus)) {
                CtStatus status;
                memcpy(&status, data, sizeof(status));
                if (status.state > CT_STATE_RUNNING ||
                    (status.state != CT_STATE_IDLE &&
                     (status.request_id == 0 || status.mode > CT_MODE_PASSIVO ||
                      status.direction > CT_DIRECTION_REVERSE || status.duration_min < 1 ||
                      status.duration_min > 60))) return;
                portENTER_CRITICAL(&cmdMux);
                lastStatus = status;
                lastStatusAt = millis();
                statusReceived = true;
                activeSessionRequestId = status.request_id;
                if (startState == 0 && status.state == CT_STATE_RUNNING &&
                    status.request_id == startPacket.request_id) startState = 1;
                portEXIT_CRITICAL(&cmdMux);
            }
            return;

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
                        discardedRequestId = a->request_id;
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
                if (a->status == CT_ABORT_STOPPED) discardedRequestId = a->request_id;
                if (abortState == 0 &&
                    (a->request_id == abortPacket.request_id || abortPacket.request_id == 0)) {
                    abortState = 1;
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

static void sendAck(const uint8_t *mac, const CtSessionData &session, uint8_t status) {
    if (!radioReady()) return;
    if (!esp_now_is_peer_exist(mac)) {
        esp_now_peer_info_t peer = {};
        memcpy(peer.peer_addr, mac, 6);
        peer.channel = 0;                     // canal atual (o da rede Wi-Fi)
        peer.encrypt = false;
        if (esp_now_add_peer(&peer) != ESP_OK) return;
    }
    CtSessionAck ack = {CT_MAGIC, CT_VERSION, CT_SESSION_ACK, session.session_id,
                        session.request_id, session.mode, status};
    esp_now_send(mac, (const uint8_t *)&ack, sizeof(ack));
}

// Grava a sessão completa. Retorna o status para o ciclo.
static uint8_t saveSession(SessionStore &store, const CtSessionData &session, const CtSample *s) {
    const uint8_t mode = session.mode;
    const int total = session.total;
    String nome = store.patientFor(session.request_id);
    if (!nome.length()) return CT_ACK_NO_PATIENT;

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
    if (!store.save(nome.c_str(), modo, data, distanciaKm, rpmMedio,
                     rows, total, id, &numero, session.request_id)) {
        return CT_ACK_SD_ERROR;
    }
    Serial.printf("Sessao recebida do ciclo: %s, %s -> sessions/%s_%d.csv\n", nome.c_str(), modo, id, numero);
    return CT_ACK_SAVED;
}

// Envia comandos pendentes para o ciclo
static void processOutgoing() {
    if (!radioReady()) return;
    uint32_t now = millis();
    static uint32_t beaconAt = 0;
    static uint32_t statusAt = 0;
    if (now - beaconAt >= CT_BEACON_INTERVAL_MS) {
        beaconAt = now;
        CtHeader beacon = {CT_MAGIC, CT_VERSION, CT_DISCOVER};
        esp_now_send(BROADCAST, reinterpret_cast<const uint8_t *>(&beacon), sizeof(beacon));
    }
    if (now - statusAt >= CT_STATUS_INTERVAL_MS) {
        statusAt = now;
        CtHeader request = {CT_MAGIC, CT_VERSION, CT_STATUS_REQUEST};
        esp_now_send(BROADCAST, reinterpret_cast<const uint8_t *>(&request), sizeof(request));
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

static bool initializeEspNow() {
    if (esp_now_init() != ESP_OK) {
        Serial.println("ESP-NOW: falha ao iniciar");
        return false;
    }
    esp_now_peer_info_t peer = {};                  // usa o canal atual do rádio
    memcpy(peer.peer_addr, BROADCAST, 6);
    if (esp_now_register_recv_cb(onReceive) != ESP_OK || esp_now_add_peer(&peer) != ESP_OK) {
        esp_now_deinit();
        Serial.println("ESP-NOW: falha ao registrar");
        return false;
    }
    Serial.println("ESP-NOW: pronto para comandos e sessoes do ciclo");
    return true;
}

static void maintainEspNow() {
    static uint32_t retryAt = 0;
    bool available = SiteServer::radioReady();
    if (espnowReady) {
        if (available && esp_now_is_peer_exist(BROADCAST)) return;
        espnowReady = false;
        esp_now_deinit();
        portENTER_CRITICAL(&cmdMux);
        statusReceived = false;
        portEXIT_CRITICAL(&cmdMux);
    }
    uint32_t now = millis();
    if (available && static_cast<int32_t>(now - retryAt) >= 0) {
        retryAt = now + CT_INIT_RETRY_MS;
        espnowReady = initializeEspNow();
    }
}

void SessionLink::task(void *param) {
    (void)param;
    while (!SiteServer::sdReady()) vTaskDelay(pdMS_TO_TICKS(200));
    SessionStore store("", SiteServer::sdMutex());
    store.recover();
    SiteServer::reloadPatients();

    // Sessão sendo montada
    static CtSample samples[CT_MAX_SAMPLES];
    uint32_t currentId = 0xFFFFFFFF;
    uint8_t currentMode = 0xFF;
    uint8_t received[CT_MAX_SAMPLES];
    uint32_t currentRequestId = 0;

    Packet p;
    for (;;) {
        maintainEspNow();
        processOutgoing();

        portENTER_CRITICAL(&cmdMux);
        uint32_t discard = discardedRequestId;
        discardedRequestId = 0;
        portEXIT_CRITICAL(&cmdMux);
        if (discard != 0) store.forgetPatient(discard);

        if (xQueueReceive(packets, &p, pdMS_TO_TICKS(25)) != pdTRUE) continue;
        const CtSessionData &d = p.data;
        if (d.request_id == 0 || d.mode > CT_MODE_PASSIVO || d.total == 0 ||
            d.total > CT_MAX_SAMPLES || d.count == 0 || d.count > CT_SAMPLES_PER_PACKET ||
            d.offset + d.count > d.total) continue;

        if (d.session_id != currentId || d.mode != currentMode || d.request_id != currentRequestId) {
            currentId = d.session_id;
            currentMode = d.mode;
            currentRequestId = d.request_id;
            memset(received, 0, sizeof(received));
        }
        memcpy(&samples[d.offset], d.samples, d.count * sizeof(CtSample));
        memset(&received[d.offset], 1, d.count);

        bool complete = true;
        for (int i = 0; i < d.total; i++) if (!received[i]) { complete = false; break; }
        if (!complete) continue;

        uint8_t status = saveSession(store, d, samples);
        sendAck(p.mac, d, status);
        if (status == CT_ACK_SAVED) {
            SiteServer::reloadPatients();
        }
        currentId = 0xFFFFFFFF;                     // a próxima sessão começa do zero
    }
}

void SessionLink::begin() {
    packets = xQueueCreate(8, sizeof(Packet));
    xTaskCreatePinnedToCore(task, "sessionLink", 6144, NULL, 1, NULL, 0);
}
