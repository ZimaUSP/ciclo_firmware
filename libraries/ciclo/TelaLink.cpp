/**
 * @file  TelaLink.cpp
 *
 * @brief Comunicação ESP-NOW entre a ESP do ciclo e a ESP da tela
 *
 * @date 12/2026
 */

#include "TelaLink.hpp"
#include "config.hpp"
#include <WiFi.h>
#include <esp_now.h>
#include <Preferences.h>
#include <string.h>

#define ACK_TIMEOUT_MS 1500

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const char *NAMESPACES[3] = {"normal", "resistivo", "passivo"};   // ordem de CT_MODE_*

enum LinkState : uint8_t {
    TL_IDLE = 0,
    TL_PENDING,     // START recebido; aguardando main_ciclo preparar/calibrar e responder
    TL_RUNNING      // sessão em andamento
};

static volatile bool started = false;
static bool starting = false;
static portMUX_TYPE startMux = portMUX_INITIALIZER_UNLOCKED;

static portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
static LinkState linkState = TL_IDLE;
static bool pendingAvailable = false;
static TelaSessionCommand pendingCmd = {};
static uint32_t activeRequestId = 0;
static uint32_t lastRejectedId = 0;
static uint8_t  lastRejectedStatus = CT_START_INVALID;
static bool abortRequested = false;
static uint32_t abortRequestId = 0;

static char lastCommand[17] = "Aguardando...";

static volatile bool ackReceived = false;
static volatile uint32_t ackId = 0;
static volatile uint8_t ackMode = 0, ackStatus = 0;

static void setLastCommandLocked(const char *txt) {
    strlcpy(lastCommand, txt, sizeof(lastCommand));
}

static void setLastCommand(const char *txt) {
    portENTER_CRITICAL(&stateMux);
    setLastCommandLocked(txt);
    portEXIT_CRITICAL(&stateMux);
}

static const char *startStatusLabel(uint8_t status) {
    switch (status) {
        case CT_START_OK:         return "START_ACK: OK";
        case CT_START_BUSY:       return "START_ACK: BUSY";
        case CT_START_INVALID:    return "START_ACK: INV";
        case CT_START_CAL_FAILED: return "START_ACK: CAL";
        default:                  return "START_ACK: ERR";
    }
}

static void sendStartAckPacket(uint32_t request_id, uint8_t status) {
    CtSessionStartAck ack = {CT_MAGIC, CT_VERSION, CT_SESSION_START_ACK, request_id, status};
    esp_err_t r = esp_now_send(BROADCAST, (const uint8_t *)&ack, sizeof(ack));
    Serial.printf("ESP-NOW: START_ACK id=%lu status=%u (%s)\n",
                  (unsigned long)request_id, (unsigned)status, r == ESP_OK ? "ok" : "falhou");
}

static void sendAbortAckPacket(uint32_t request_id, uint8_t status) {
    CtSessionAbortAck ack = {CT_MAGIC, CT_VERSION, CT_SESSION_ABORT_ACK, request_id, status};
    esp_err_t r = esp_now_send(BROADCAST, (const uint8_t *)&ack, sizeof(ack));
    Serial.printf("ESP-NOW: ABORT_ACK id=%lu status=%u (%s)\n",
                  (unsigned long)request_id, (unsigned)status, r == ESP_OK ? "ok" : "falhou");
}

static bool validateStartParams(const CtSessionStart *s) {
    if (s->request_id == 0) return false;
    if (s->mode > CT_MODE_PASSIVO) return false;
    if (s->duration_min < 1 || s->duration_min > 60) return false;
    if (s->mode == CT_MODE_PASSIVO && (s->param < 15 || s->param > 80)) return false;
    if (s->mode == CT_MODE_RESISTIVO && (!RESISTIVE_TEST_ENABLED || s->param < 1 || s->param > RESISTIVE_LEVEL_COUNT)) return false;
    return true;
}

static void handleStartPacket(const CtSessionStart *s) {
    bool sendNow = false;
    uint8_t replyStatus = CT_START_INVALID;

    portENTER_CRITICAL(&stateMux);
    if (linkState == TL_RUNNING) {
        if (s->request_id != 0 && s->request_id == activeRequestId) {
            // Retry da tela porque o primeiro ACK OK se perdeu: idempotente
            sendNow = true;
            replyStatus = CT_START_OK;
            setLastCommandLocked("START_ACK: OK");
        } else {
            sendNow = true;
            replyStatus = CT_START_BUSY;
            setLastCommandLocked("START_ACK: BUSY");
        }
    } else if (linkState == TL_PENDING) {
        if (s->request_id != 0 && s->request_id == activeRequestId) {
            // Mesmo pedido ainda em preparação/calibração: ignora retry sem responder BUSY
            sendNow = false;
        } else {
            sendNow = true;
            replyStatus = CT_START_BUSY;
            setLastCommandLocked("START_ACK: BUSY");
        }
    } else { // TL_IDLE
        if (s->request_id != 0 && s->request_id == lastRejectedId) {
            // Retry de um pedido já recusado (ex.: falha na calibração): repete o mesmo status
            sendNow = true;
            replyStatus = lastRejectedStatus;
            setLastCommandLocked(startStatusLabel(replyStatus));
        } else if (!validateStartParams(s)) {
            sendNow = true;
            replyStatus = CT_START_INVALID;
            lastRejectedId = s->request_id;
            lastRejectedStatus = CT_START_INVALID;
            setLastCommandLocked("START_ACK: INV");
        } else {
            linkState = TL_PENDING;
            pendingAvailable = true;
            pendingCmd.request_id = s->request_id;
            pendingCmd.mode = s->mode;
            pendingCmd.duration_min = s->duration_min;
            pendingCmd.param = s->param;
            activeRequestId = s->request_id;
            abortRequested = false;
            abortRequestId = 0;
            setLastCommandLocked("CT_SESSION_START");
        }
    }
    portEXIT_CRITICAL(&stateMux);

    if (sendNow) {
        sendStartAckPacket(s->request_id, replyStatus);
    } else {
        Serial.printf("ESP-NOW: CT_SESSION_START id=%lu mode=%u dur=%u param=%u\n",
                      (unsigned long)s->request_id, (unsigned)s->mode,
                      (unsigned)s->duration_min, (unsigned)s->param);
    }
}

static void handleAbortPacket(const CtSessionAbort *a) {
    bool sendIdleNow = false;

    portENTER_CRITICAL(&stateMux);
    if (linkState == TL_IDLE) {
        sendIdleNow = true;
        setLastCommandLocked("ABORT_ACK: IDLE");
    } else if (a->request_id == 0 || a->request_id == activeRequestId) {
        abortRequested = true;
        abortRequestId = a->request_id;
        setLastCommandLocked("CT_SESSION_ABORT");
    }
    portEXIT_CRITICAL(&stateMux);

    if (sendIdleNow) {
        sendAbortAckPacket(a->request_id, CT_ABORT_IDLE);
    } else {
        Serial.printf("ESP-NOW: CT_SESSION_ABORT recebido id=%lu\n", (unsigned long)a->request_id);
    }
}

static void onReceive(const uint8_t *mac, const uint8_t *data, int len) {
    (void)mac;
    if (len < (int)sizeof(CtHeader)) return;
    const CtHeader *h = (const CtHeader *)data;
    if (h->magic != CT_MAGIC || h->version != CT_VERSION) return;

    switch (h->type) {
        case CT_PING:
            if (len == (int)sizeof(CtPing)) {
                CtPing pong = {CT_MAGIC, CT_VERSION, CT_PONG};
                esp_err_t r = esp_now_send(BROADCAST, (const uint8_t *)&pong, sizeof(pong));
                setLastCommand("CT_PING -> PONG");
                Serial.printf("ESP-NOW: ping da tela recebido, resposta %s\n", r == ESP_OK ? "enviada" : "falhou");
            }
            break;

        case CT_SESSION_ACK:
            if (len == (int)sizeof(CtSessionAck)) {
                const CtSessionAck *a = (const CtSessionAck *)data;
                ackId = a->session_id;
                ackMode = a->mode;
                ackStatus = a->status;
                ackReceived = true;
                setLastCommand(a->status == CT_ACK_SAVED ? "DATA_ACK: SAVED" : "DATA_ACK: ERR");
            }
            break;

        case CT_SESSION_START:
            if (len == (int)sizeof(CtSessionStart)) {
                handleStartPacket((const CtSessionStart *)data);
            }
            break;

        case CT_SESSION_ABORT:
            if (len == (int)sizeof(CtSessionAbort)) {
                handleAbortPacket((const CtSessionAbort *)data);
            }
            break;

        default:
            break;
    }
}

// Pode ser chamada pela tarefa do Wi-Fi e pelo loop: só uma liga o ESP-NOW
static bool start() {
    if (started) return true;
    if (WiFi.status() != WL_CONNECTED) return false;      // ESP-NOW usa o canal do Wi-Fi
    portENTER_CRITICAL(&startMux);
    bool busy = starting;
    starting = true;
    portEXIT_CRITICAL(&startMux);
    if (busy) return false;

    // Sem economia de energia: com ela o rádio dorme entre os beacons do roteador
    // e perde os pacotes ESP-NOW da tela (a tela também desliga)
    WiFi.setSleep(false);
    bool ok = esp_now_init() == ESP_OK;
    Serial.printf("ESP-NOW: %s (canal %d)\n", ok ? "ligado" : "falha ao ligar", (int)WiFi.channel());
    if (ok) {
        esp_now_register_recv_cb(onReceive);
        esp_now_peer_info_t peer = {};
        memcpy(peer.peer_addr, BROADCAST, 6);
        peer.channel = 0;                                 // canal atual
        peer.encrypt = false;
        esp_now_add_peer(&peer);
        started = true;
    }
    starting = false;
    return ok;
}

bool telaLinkBegin() {
    return start();
}

bool telaLinkTakeStartCommand(TelaSessionCommand *out) {
    if (!out) return false;
    bool found = false;
    portENTER_CRITICAL(&stateMux);
    if (linkState == TL_PENDING && pendingAvailable) {
        *out = pendingCmd;
        pendingAvailable = false;
        found = true;
    }
    portEXIT_CRITICAL(&stateMux);
    return found;
}

void telaLinkRespondStart(uint32_t request_id, uint8_t status) {
    portENTER_CRITICAL(&stateMux);
    if (status == CT_START_OK) {
        linkState = TL_RUNNING;
        activeRequestId = request_id;
        lastRejectedId = 0;
    } else {
        linkState = TL_IDLE;
        activeRequestId = 0;
        pendingAvailable = false;
        abortRequested = false;
        lastRejectedId = request_id;
        lastRejectedStatus = status;
    }
    setLastCommandLocked(startStatusLabel(status));
    portEXIT_CRITICAL(&stateMux);

    sendStartAckPacket(request_id, status);
}

bool telaLinkAbortRequested() {
    portENTER_CRITICAL(&stateMux);
    bool aborted = abortRequested;
    portEXIT_CRITICAL(&stateMux);
    return aborted;
}

void telaLinkConfirmAbort() {
    uint32_t reqId = 0;
    portENTER_CRITICAL(&stateMux);
    reqId = abortRequestId;
    abortRequested = false;
    abortRequestId = 0;
    pendingAvailable = false;
    linkState = TL_IDLE;
    activeRequestId = 0;
    setLastCommandLocked("ABORT_ACK: STOP");
    portEXIT_CRITICAL(&stateMux);

    sendAbortAckPacket(reqId, CT_ABORT_STOPPED);
    delay(20);
    sendAbortAckPacket(reqId, CT_ABORT_STOPPED);
    delay(50);
}

void telaLinkFinishSession() {
    portENTER_CRITICAL(&stateMux);
    linkState = TL_IDLE;
    activeRequestId = 0;
    pendingAvailable = false;
    abortRequested = false;
    abortRequestId = 0;
    portEXIT_CRITICAL(&stateMux);
}

void telaLinkGetLastCommand(char *out, size_t len) {
    if (!out || len == 0) return;
    portENTER_CRITICAL(&stateMux);
    strlcpy(out, lastCommand, len);
    portEXIT_CRITICAL(&stateMux);
}

static int pendingSessions(Memory *saved, uint8_t mode) {
    if (mode == CT_MODE_NORMAL) return saved->get_saved_sessions_normal();
    if (mode == CT_MODE_RESISTIVO) return saved->get_saved_sessions_resistivo();
    return saved->get_saved_sessions_passivo();
}

// Manda a sessão mais antiga do modo. true = a tela gravou e a sessão foi apagada.
static bool sendOldest(Memory *saved, uint8_t mode) {
    const char *ns = NAMESPACES[mode];

    // Índice e tamanho da sessão mais antiga, lidos como a Memory grava
    Preferences pref;
    pref.begin(ns, true);
    int old = pref.getInt("old", 0);
    int size = pref.getBytesLength((String(old) + "_tempo").c_str()) / sizeof(int);
    pref.end();

    // Normal e Passivo gravam contador + 1 posições (última não é amostra);
    // Resistivo (versão com níveis) grava exatamente contador amostras.
    int validSamples = (mode == CT_MODE_RESISTIVO) ? size : (size - 1);
    int total = min(validSamples, CT_MAX_SAMPLES);
    if (total <= 0) {                                     // sessão vazia: só descarta
        saved->change_namespace(ns);
        saved->remove_old();
        return true;
    }

    int *tempo = (int *)calloc(size, sizeof(int));
    double *values = (double *)calloc(size, sizeof(double));
    if (!tempo || !values) { free(tempo); free(values); return false; }
    if (mode == CT_MODE_NORMAL) saved->get_normal(0, tempo, values);
    else if (mode == CT_MODE_RESISTIVO) saved->get_resistivo(0, tempo, values);
    else saved->get_passivo(0, tempo, values);

    ackReceived = false;
    CtSessionData d = {};
    d.magic = CT_MAGIC;
    d.version = CT_VERSION;
    d.type = CT_SESSION_DATA;
    d.session_id = old;
    d.mode = mode;
    d.total = total;
    for (int offset = 0; offset < total; offset += CT_SAMPLES_PER_PACKET) {
        d.offset = offset;
        d.count = min(CT_SAMPLES_PER_PACKET, total - offset);
        for (int i = 0; i < d.count; i++) {
            d.samples[i].tempo_ms = tempo[offset + i];
            d.samples[i].valor = values[offset + i];
        }
        esp_now_send(BROADCAST, (const uint8_t *)&d, sizeof(d));
        delay(5);
    }
    free(tempo);
    free(values);

    uint32_t t0 = millis();
    while (millis() - t0 < ACK_TIMEOUT_MS) {
        if (ackReceived && ackId == (uint32_t)old && ackMode == mode) {
            if (ackStatus != CT_ACK_SAVED) return false;  // tela não gravou: guarda a sessão
            saved->change_namespace(ns);
            saved->remove_old();
            Serial.printf("Sessao %s #%d entregue a tela e apagada\n", ns, old);
            return true;
        }
        delay(10);
    }
    return false;                                         // sem resposta da tela
}

static bool sending = false;
static portMUX_TYPE sendMux = portMUX_INITIALIZER_UNLOCKED;

void telaLinkSendPending(Memory *saved) {
    if (!start()) return;
    portENTER_CRITICAL(&sendMux);                         // um envio por vez (Wi-Fi e loop)
    bool busy = sending;
    sending = true;
    portEXIT_CRITICAL(&sendMux);
    if (busy) return;

    bool ok = true;
    for (uint8_t mode = CT_MODE_NORMAL; ok && mode <= CT_MODE_PASSIVO; mode++) {
        while (ok && pendingSessions(saved, mode) > 0) {
            ok = sendOldest(saved, mode);                 // tela fora do ar: tenta depois
        }
    }
    sending = false;
}
