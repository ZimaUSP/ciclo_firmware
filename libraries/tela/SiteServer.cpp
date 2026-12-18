/**
 * @file  SiteServer.cpp
 *
 * @brief SiteServer Class: serve o site e os CSVs do cartão microSD pelo Wi-Fi
 *
 * @date 12/2026
 */

#include "SiteServer.hpp"
#include "config.hpp"
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <WiFiManager.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include <SPI.h>
#include <SD.h>
#include <atomic>

static SPIClass sdSPI(VSPI);
static WebServer server(80);
static SemaphoreHandle_t sdLock;               // todo acesso ao SD pega este mutex
static volatile bool sdMounted = false;

bool SiteServer::sdReady() { return sdMounted; }
SemaphoreHandle_t SiteServer::sdMutex() { return sdLock; }
static uint8_t chunkBuf[2048];                  // arquivos vão em pedaços de 2 KB

static char ipText[48] = "Iniciando...";
static portMUX_TYPE ipMux = portMUX_INITIALIZER_UNLOCKED;

// ---------------------------------------------------------------------
static void setText(const char *text) {
    portENTER_CRITICAL(&ipMux);
    strncpy(ipText, text, sizeof(ipText) - 1);
    ipText[sizeof(ipText) - 1] = '\0';
    portEXIT_CRITICAL(&ipMux);
}

void SiteServer::addressText(char *out, size_t len) {
    portENTER_CRITICAL(&ipMux);
    strncpy(out, ipText, len - 1);
    out[len - 1] = '\0';
    portEXIT_CRITICAL(&ipMux);
}

static void led(bool r, bool g, bool b) {
    digitalWrite(LED_R, r ? LOW : HIGH);
    digitalWrite(LED_G, g ? LOW : HIGH);
    digitalWrite(LED_B, b ? LOW : HIGH);
}

// ---------------------------------------------------------------------
static bool mountSD() {
    if (!SD.begin(SD_CS, sdSPI, SD_FREQ)) return false;
    if (SD.cardType() == CARD_NONE) { SD.end(); return false; }
    return true;
}

static void listDir(const char *path) {
    File dir = SD.open(path);
    if (!dir || !dir.isDirectory()) {
        Serial.printf("  %s  (folder not found)\n", path);
        if (dir) dir.close();
        return;
    }
    Serial.printf("  %s\n", path);
    File f = dir.openNextFile();
    while (f) {
        Serial.printf("    %s%s  %u bytes\n", f.isDirectory() ? "[dir] " : "",
                      f.name(), (unsigned)f.size());
        f.close();
        f = dir.openNextFile();
    }
    dir.close();
}

static void checkCard() {
    Serial.println("SD card contents:");
    listDir("/");
    listDir("/patients");
    listDir("/sessions");
    if (!SD.exists("/index.html.gz") && !SD.exists("/index.html"))
        Serial.println("WARNING: neither /index.html.gz nor /index.html is on the card.");
    if (!SD.exists("/patients.csv"))
        Serial.println("WARNING: /patients.csv is not on the card.");
    if (!SD.exists("/sessions/base-session.csv") && !SD.exists("/base-session.csv"))
        Serial.println("WARNING: base-session.csv is not on the card (session chart will fail).");
}

// ---------------------------------------------------------------------
// Nomes permitidos: letras, números, '_' e '-'. Também recusa "..", "%",
// espaços, acentos e arquivos *.tmp.
static bool validName(const String &s) {
    if (s.length() == 0 || s.length() > 40) return false;
    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];
        if (!isalnum((unsigned char)c) && c != '_' && c != '-') return false;
    }
    return true;
}

// Permitidos: /<nome>.csv, /patients/<nome>.csv, /sessions/<nome>.csv
static bool allowedCsv(const String &uri) {
    if (!uri.startsWith("/") || !uri.endsWith(".csv")) return false;
    String p = uri.substring(1, uri.length() - 4);    // tira a '/' inicial e ".csv"
    int slash = p.indexOf('/');
    if (slash < 0) return validName(p);
    String dir  = p.substring(0, slash);
    String name = p.substring(slash + 1);
    if (dir != "patients" && dir != "sessions") return false;
    return validName(name);                           // uma segunda '/' falha aqui
}

// Envia um arquivo do cartão em pedaços. Retorna false se ele não existe.
// O mutex do SD é pego a cada pedaço, não durante o envio inteiro.
static bool streamFromSD(const char *path, const char *contentType, bool gz,
                         const char *cacheControl) {
    xSemaphoreTake(sdLock, portMAX_DELAY);
    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
        if (f) f.close();
        xSemaphoreGive(sdLock);
        return false;
    }
    size_t size = f.size();
    xSemaphoreGive(sdLock);

    server.setContentLength(size);
    if (gz) server.sendHeader("Content-Encoding", "gzip");
    server.sendHeader("Cache-Control", cacheControl);
    server.send(200, contentType, "");                // só os cabeçalhos

    auto client = server.client();
    size_t sent = 0;
    while (sent < size && client.connected()) {
        xSemaphoreTake(sdLock, portMAX_DELAY);
        size_t n = f.read(chunkBuf, sizeof(chunkBuf));
        xSemaphoreGive(sdLock);
        if (n == 0) break;
        if (client.write(chunkBuf, n) != n) break;      // o navegador fechou a conexão
        sent += n;
    }

    xSemaphoreTake(sdLock, portMAX_DELAY);
    f.close();
    xSemaphoreGive(sdLock);

    Serial.printf("GET %s -> 200 (%u/%u bytes)\n", path, (unsigned)sent, (unsigned)size);
    return true;
}

static void handleRoot() {
    if (streamFromSD("/index.html.gz", "text/html", true, "no-cache")) return;
    if (streamFromSD("/index.html", "text/html", false, "no-cache")) return;
    Serial.println("GET / -> 500 (site not on SD card)");
    server.send(500, "text/plain",
                "Site not found on the SD card (index.html.gz or index.html).");
}

static void handleRequest() {
    String uri = server.uri();

    if (server.method() != HTTP_GET) {
        server.send(405, "text/plain", "Read-only");
        return;
    }
    if (uri == "/index.html") { handleRoot(); return; }

    if (allowedCsv(uri) &&
        streamFromSD(uri.c_str(), "text/csv; charset=utf-8", false, "no-store")) {
        return;
    }

    Serial.printf("GET %s -> 404\n", uri.c_str());
    server.send(404, "text/plain", "Not found");
}

// ---------------------------------------------------------------------
static std::atomic<bool> wifiSetupPendingOrActive{true};
static std::atomic<bool> radioConfigured{false};

static String patientNames;                              // lista de pacientes
static volatile unsigned patientListVersion = 0;         // versao da lista de pacientes
static SemaphoreHandle_t patientListLock = NULL;

static void trim(char *s) {
    char *start = s;
    while (*start == ' ' || *start == '\t') start++;
    if (start != s) memmove(s, start, strlen(start) + 1);
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = '\0';
}

// Carrega os pacientes de /patients.csv
static void loadPatients() {
    String list;
    int count = 0;

    xSemaphoreTake(sdLock, portMAX_DELAY);
    File f = SD.open("/patients.csv", FILE_READ);
    if (f && !f.isDirectory()) {
        bool header = true;
        while (f.available()) {
            String line = f.readStringUntil('\n');
            if (header) { header = false; continue; }
            int comma = line.indexOf(',');
            String nameStr = (comma > 0) ? line.substring(0, comma) : line;
            char nome[64];
            strlcpy(nome, nameStr.c_str(), sizeof(nome));
            trim(nome);
            if (nome[0] == '\0') continue;
            if (list.length() > 0) list += '\n';
            list += nome;
            count++;
        }
    }
    if (f) f.close();
    xSemaphoreGive(sdLock);

    if (patientListLock) xSemaphoreTake(patientListLock, portMAX_DELAY);
    patientNames = list;
    patientListVersion = patientListVersion + 1;
    if (patientListLock) xSemaphoreGive(patientListLock);

    Serial.printf("Patients: %d loaded from /patients.csv\n", count);
}

unsigned SiteServer::patientList(char *out, size_t len) {
    if (out == NULL || len == 0) {
        return patientListVersion;
    }
    if (patientListLock) xSemaphoreTake(patientListLock, portMAX_DELAY);
    strlcpy(out, patientNames.c_str(), len);
    unsigned version = patientListVersion;
    if (patientListLock) xSemaphoreGive(patientListLock);
    return version;
}

void SiteServer::reloadPatients() {
    if (!sdMounted) return;
    loadPatients();
}

void SiteServer::configureWiFi() {
    wifiSetupPendingOrActive = true;
}

bool SiteServer::radioReady() {
    return radioConfigured && !wifiSetupPendingOrActive;
}

static void showConfigPortal(WiFiManager *manager) {
    setText("Conecte em " WIFI_SETUP_AP);
    led(false, true, true);
    Serial.printf("Connect to %s and open http://%s/\n",
                  manager->getConfigPortalSSID().c_str(), WiFi.softAPIP().toString().c_str());
}

static void updateText() {
    char text[48];
    snprintf(text, sizeof(text), "http://%s", WiFi.localIP().toString().c_str());
    setText(text);
}

static void printAddress() {
    Serial.println("------------------------------------------------");
    Serial.printf("Connected to \"%s\" (channel %d)\n", WiFi.SSID().c_str(), (int)WiFi.channel());
    Serial.printf("Open on the laptop:  http://%s/\n", WiFi.localIP().toString().c_str());
    Serial.printf("                 or  http://%s.local/\n", SITE_HOSTNAME);
    Serial.println("------------------------------------------------");
}

static void startSite() {
    server.begin();
    if (MDNS.begin(SITE_HOSTNAME)) {
        MDNS.addService("http", "tcp", 80);
    } else {
        Serial.println("mDNS failed: use the IP address.");
    }
    led(false, true, false);                          // verde: no Wi-Fi
    updateText();
    printAddress();
}

static void stopSite() {
    server.stop();
    MDNS.end();
}

// ---------------------------------------------------------------------
void SiteServer::task(void *param) {
    // Sem troca a quente: o cartão precisa estar no slot ao ligar.
    // Sem cartão, tenta de novo a cada 3 s; o resto da placa continua funcionando.
    while (!mountSD()) {
        led(true, false, false);
        setText("Sem cartao SD");
        Serial.println("SD card not found. Insert it (FAT32) and press RESET.");
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
    led(false, false, true);
    Serial.printf("SD card OK (%llu MB)\n",
                  (unsigned long long)(SD.cardSize() / (1024ULL * 1024ULL)));
    checkCard();
    sdMounted = true;
    loadPatients();

    WiFi.setHostname(SITE_HOSTNAME);                  // antes de mode/begin
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.setSleep(false);                             // páginas carregam mais rápido

    WiFiManager wm;
    wm.setEnableConfigPortal(false);                  // portal só quando solicitado
    wm.setConnectTimeout(WIFI_CONNECT_TIMEOUT_S);
    wm.setWiFiAutoReconnect(false);
    wm.setConfigPortalTimeout(180);
    wm.setAPClientCheck(false);
    wm.setWebPortalClientCheck(false);
    wm.setAPCallback(showConfigPortal);

    server.on("/", HTTP_GET, handleRoot);
    server.onNotFound(handleRequest);

    Preferences prefs;
    prefs.begin("tela", false);
    uint8_t channel = prefs.getUChar("canal", ESPNOW_DEFAULT_CHANNEL);
    if (channel < 1 || channel > 13) channel = ESPNOW_DEFAULT_CHANNEL;

    bool firstConnection = true;
    bool siteRunning = false;
    uint32_t lastLog = millis();
    for (;;) {
        // O portal usa a mesma porta HTTP do site. Esta tarefa pode esperar;
        // o loop da tela continua rodando no outro núcleo.
        if (wifiSetupPendingOrActive) {
            radioConfigured = false;
            if (siteRunning) {
                stopSite();
                siteRunning = false;
            }
            if (firstConnection) {
                firstConnection = false;
                setText("Conectando ao Wi-Fi...");
                wm.autoConnect(WIFI_SETUP_AP);
            } else {
                wm.startConfigPortal(WIFI_SETUP_AP);
            }
            WiFi.mode(WIFI_STA);
            // Reconectar em segundo plano pode trocar o canal durante o exercício.
            WiFi.setAutoReconnect(false);
            if (WiFi.status() != WL_CONNECTED) {
                WiFi.disconnect();                   // cancela a tentativa sem apagar credenciais
                led(true, false, true);
                setText("Sem Wi-Fi");
            }
            wifiSetupPendingOrActive = false;
        }

        const bool online = WiFi.status() == WL_CONNECTED;
        if (siteRunning && !online) {
            stopSite();
            siteRunning = false;
            led(true, false, true);
            setText("Sem Wi-Fi");
        }
        if (!siteRunning && online) {
            startSite();
            siteRunning = true;
        }
        int currentChannel = WiFi.channel();
        if (online && currentChannel > 0 && currentChannel != channel) {
            channel = currentChannel;
            prefs.putUChar("canal", channel);
        }
        radioConfigured = online || currentChannel == channel ||
                          esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE) == ESP_OK;
        if (siteRunning) server.handleClient();

        // Linha de status a cada 30 s (endereço + memória)
        if (millis() - lastLog > 30000) {
            lastLog = millis();
            Serial.printf("[%s] http://%s/  free heap %u  min %u\n",
                          online ? "online" : "offline",
                          WiFi.localIP().toString().c_str(),
                          (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

void SiteServer::begin() {
    pinMode(LED_R, OUTPUT);
    pinMode(LED_G, OUTPUT);
    pinMode(LED_B, OUTPUT);
    led(false, false, true);

    sdLock = xSemaphoreCreateMutex();
    patientListLock = xSemaphoreCreateMutex();
    sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);

    // núcleo 0; o loop() do Arduino roda no núcleo 1
    xTaskCreatePinnedToCore(task, "siteServer", 8192, NULL, 1, NULL, 0);
}
