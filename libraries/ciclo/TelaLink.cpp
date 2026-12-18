// Comunicacao ESP-NOW entre o ciclo e a tela

#include "TelaLink.hpp"
#include "config.hpp"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include <string.h>

static constexpr uint32_t ACK_TIMEOUT_MS = 1500;
static constexpr uint32_t UPLOAD_RETRY_MS = 3000;

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

enum LinkState : uint8_t {
    TL_IDLE = 0,
    TL_PENDING,     // aguardando inicio da sessao
    TL_RUNNING      // sessao em andamento
};

static bool started = false;

static portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
static LinkState linkState = TL_IDLE;
static bool pendingAvailable = false;
static TelaSessionCommand pendingCmd = {};
static uint32_t activeRequestId = 0;
static uint32_t sessionDeadline = 0;
static uint32_t lastBeaconAt = 0;
static bool telaFound = false;
static bool tuning = false;
static uint32_t lastRejectedId = 0;
static uint8_t  lastRejectedStatus = CT_START_INVALID;
static bool abortRequested = false;
static uint32_t abortRequestId = 0;

static char lastCommand[17] = "Aguardando...";

static CtSessionAck lastAck = {};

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
    if (s->direction != CT_DIRECTION_DEFAULT && s->direction != CT_DIRECTION_REVERSE) return false;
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
            // Reenvio do mesmo pedido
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
            // Ignora reenvio enquanto prepara
            sendNow = false;
        } else {
            sendNow = true;
            replyStatus = CT_START_BUSY;
            setLastCommandLocked("START_ACK: BUSY");
        }
    } else if (telaFound && !tuning) { // TL_IDLE
        if (s->request_id != 0 && s->request_id == lastRejectedId) {
            // Repete o erro do pedido recusado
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
            pendingCmd.direction = s->direction;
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
        case CT_DISCOVER:
            if (len == sizeof(CtHeader)) {
                portENTER_CRITICAL(&stateMux);
                if (!tuning) {
                    telaFound = true;
                    lastBeaconAt = millis();
                }
                portEXIT_CRITICAL(&stateMux);
            }
            break;

        case CT_STATUS_REQUEST:
            if (len == sizeof(CtHeader)) {
                CtStatus status = {{CT_MAGIC, CT_VERSION, CT_STATUS}, 0, 0, CT_STATE_IDLE, 0, 0, 0};
                portENTER_CRITICAL(&stateMux);
                if (telaFound && !tuning && linkState != TL_IDLE) {
                    status.request_id = activeRequestId;
                    status.mode = pendingCmd.mode;
                    status.direction = pendingCmd.direction;
                    status.duration_min = pendingCmd.duration_min;
                    status.state = linkState == TL_RUNNING ? CT_STATE_RUNNING : CT_STATE_PREPARING;
                    if (linkState == TL_RUNNING) {
                        int32_t remaining = static_cast<int32_t>(sessionDeadline - millis());
                        if (remaining > 0) status.remaining_ms = remaining;
                    }
                }
                bool reply = telaFound && !tuning;
                portEXIT_CRITICAL(&stateMux);
                if (reply) esp_now_send(BROADCAST, reinterpret_cast<const uint8_t *>(&status), sizeof(status));
            }
            break;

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
                portENTER_CRITICAL(&stateMux);
                lastAck = *a;
                setLastCommandLocked(a->status == CT_ACK_SAVED ? "DATA_ACK: SAVED" : "DATA_ACK: ERR");
                portEXIT_CRITICAL(&stateMux);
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

bool telaLinkBegin() {
    if (started) return true;
    static uint32_t retryAt = 0;
    const uint32_t now = millis();
    if (static_cast<int32_t>(now - retryAt) < 0) return false;
    retryAt = now + CT_INIT_RETRY_MS;
    if (!WiFi.mode(WIFI_STA)) return false;
    WiFi.setSleep(false);
    if (esp_now_init() != ESP_OK) {
        Serial.println("ESP-NOW: falha ao iniciar");
        return false;
    }
    esp_now_peer_info_t peer = {};                         // usa o canal atual
    memcpy(peer.peer_addr, BROADCAST, 6);
    if (esp_now_register_recv_cb(onReceive) != ESP_OK || esp_now_add_peer(&peer) != ESP_OK) {
        esp_now_deinit();
        Serial.println("ESP-NOW: falha ao registrar");
        return false;
    }
    started = true;
    Serial.println("ESP-NOW: buscando tela");
    return true;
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

void telaLinkRespondStart(uint32_t request_id, uint8_t status, uint32_t duration_ms) {
    portENTER_CRITICAL(&stateMux);
    if (status == CT_START_OK) {
        linkState = TL_RUNNING;
        activeRequestId = request_id;
        sessionDeadline = millis() + duration_ms;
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
    reqId = (abortRequestId != 0) ? abortRequestId : activeRequestId;
    lastRejectedId = activeRequestId;
    lastRejectedStatus = CT_START_INVALID;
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
    lastRejectedId = activeRequestId;
    lastRejectedStatus = CT_START_INVALID;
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

// Envia a sessao mais antiga do modo
static bool sendOldest(Memory *saved, uint8_t mode) {
    const char *ns = Memory::trackedNamespace(mode);

    // Le indice e tamanho da sessao salva
    Preferences pref;
    pref.begin(ns, true);
    int old = pref.getInt("old", 0);
    String key = String(old);
    int size = pref.getBytesLength((key + "_tempo").c_str()) / sizeof(int);
    size_t valueBytes = pref.getBytesLength((key + "_values").c_str());
    uint32_t requestId = pref.getUInt((key + "_req").c_str(), 0);
    pref.end();

    // Todos os modos salvam exatamente 'contador' amostras validas
    int total = min(size, CT_MAX_SAMPLES);
    if (total <= 0 || requestId == 0 || valueBytes != size * sizeof(double)) {
        setLastCommand("Erro na sessao");
        return false;
    }

    int *tempo = (int *)calloc(size, sizeof(int));
    double *values = (double *)calloc(size, sizeof(double));
    if (!tempo || !values) { free(tempo); free(values); return false; }
    saved->get(0, tempo, values);

    portENTER_CRITICAL(&stateMux);
    lastAck = {};
    portEXIT_CRITICAL(&stateMux);
    CtSessionData d = {};
    d.magic = CT_MAGIC;
    d.version = CT_VERSION;
    d.type = CT_SESSION_DATA;
    d.session_id = old;
    d.request_id = requestId;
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
        portENTER_CRITICAL(&stateMux);
        CtSessionAck ack = lastAck;
        portEXIT_CRITICAL(&stateMux);
        if (ack.request_id == requestId && ack.session_id == (uint32_t)old && ack.mode == mode) {
            if (ack.status != CT_ACK_SAVED || !saved->remove_old()) return false;
            Serial.printf("Sessao %s #%d entregue a tela e apagada\n", ns, old);
            return true;
        }
        delay(10);
    }
    return false;                                         // sem resposta da tela
}

static void scanNextChannel() {
    static uint8_t channel = 0;
    wifi_country_t country = {};
    if (esp_wifi_get_country(&country) == ESP_OK && country.nchan != 0) {
        if (channel < country.schan || channel + 1 >= country.schan + country.nchan) {
            channel = country.schan;
        } else {
            channel++;
        }
        esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    }
    portENTER_CRITICAL(&stateMux);
    tuning = false;
    portEXIT_CRITICAL(&stateMux);
}

static void uploadNextSession(Memory *saved) {
    static uint8_t nextMode = CT_MODE_NORMAL;
    for (uint8_t attempt = 0; attempt <= CT_MODE_PASSIVO; attempt++) {
        uint8_t mode = nextMode;
        nextMode = mode == CT_MODE_PASSIVO ? CT_MODE_NORMAL : mode + 1;
        saved->change_namespace(Memory::trackedNamespace(mode));
        if (saved->pending() > 0) {
            sendOldest(saved, mode);
            return;
        }
    }
}

void telaLinkPoll(Memory *saved) {
    static uint32_t lastScanAt = 0;
    static uint32_t lastUploadAt = 0;
    if (!telaLinkBegin()) return;

    uint32_t now = millis();
    portENTER_CRITICAL(&stateMux);
    bool idle = linkState == TL_IDLE;
    if (idle && now - lastBeaconAt > CT_LINK_TIMEOUT_MS) telaFound = false;
    bool scan = idle && !telaFound && now - lastScanAt >= CT_CHANNEL_DWELL_MS;
    bool upload = idle && telaFound && now - lastUploadAt >= UPLOAD_RETRY_MS;
    // Reserva a troca antes de liberar o callback de recepção.
    tuning = scan;
    portEXIT_CRITICAL(&stateMux);

    if (scan) {
        lastScanAt = now;
        scanNextChannel();
    } else if (upload) {
        lastUploadAt = now;
        uploadNextSession(saved);
    }
}
