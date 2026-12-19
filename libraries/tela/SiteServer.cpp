/**
 * @file  SiteServer.cpp
 *
 * @brief SiteServer Class: serve o site e os CSVs do cartão microSD pelo Wi-Fi
 *
 * @date 12/2026
 */

#include "SiteServer.hpp"
#include "SessionStore.hpp"
#include "config.hpp"
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <SPI.h>
#include <SD.h>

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
// Wi-Fi: as redes vêm do cartão (WIFI_LIST_FILE). A tela Configurações mostra a
// lista; GETIP chama connectTo() com a rede escolhida. A última rede usada fica
// salva na placa (Preferences) e é reconectada ao ligar.
struct Network {
    char ssid[33];
    char pass[65];
};
static Network networks[WIFI_MAX_NETWORKS];
static int networkCount = 0;
static char networkNames[WIFI_MAX_NETWORKS * 34] = "";   // nomes, um por linha
static volatile unsigned networkListVersion = 0;         // 0 = ainda não carregada
static portMUX_TYPE listMux = portMUX_INITIALIZER_UNLOCKED;

static String patientNames;                              // lista de pacientes
static volatile unsigned patientListVersion = 0;         // versao da lista de pacientes
static SemaphoreHandle_t patientListLock = NULL;

static char requestedSsid[33] = "";                      // pedido da tela (GETIP)
static volatile bool connectRequested = false;
static portMUX_TYPE requestMux = portMUX_INITIALIZER_UNLOCKED;

static char currentSsid[33] = "";                        // rede em uso / tentando
static volatile bool connecting = false;
static bool wasConnected = false;
static bool lastConnectFailed = false;
static uint32_t connectStarted = 0;
static Preferences prefs;

static void trim(char *s) {
    char *start = s;
    while (*start == ' ' || *start == '\t') start++;
    if (start != s) memmove(s, start, strlen(start) + 1);
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = '\0';
}

static void recoverWifiFileLocked() {
    const char *tmp = "/wifi/redes.tmp";
    if (SD.exists(tmp)) {
        if (SD.exists(WIFI_LIST_FILE)) SD.remove(tmp);
        else SD.rename(tmp, WIFI_LIST_FILE);
    }
}

// Lê WIFI_LIST_FILE: cabeçalho "ssid,senha" e uma rede por linha. A senha é
// tudo depois da primeira vírgula (pode ter vírgulas).
static void loadNetworks() {
    Network loaded[WIFI_MAX_NETWORKS];
    int count = 0;
    char list[sizeof(networkNames)] = "";

    xSemaphoreTake(sdLock, portMAX_DELAY);
    recoverWifiFileLocked();
    File f = SD.open(WIFI_LIST_FILE, FILE_READ);
    if (f && !f.isDirectory()) {
        bool header = true;
        while (f.available() && count < WIFI_MAX_NETWORKS) {
            String line = f.readStringUntil('\n');
            if (header) { header = false; continue; }
            int comma = line.indexOf(',');
            if (comma <= 0) continue;
            Network &n = loaded[count];
            strlcpy(n.ssid, line.substring(0, comma).c_str(), sizeof(n.ssid));
            strlcpy(n.pass, line.substring(comma + 1).c_str(), sizeof(n.pass));
            trim(n.ssid);
            trim(n.pass);
            if (n.ssid[0] == '\0') continue;
            if (list[0] != '\0') strlcat(list, "\n", sizeof(list));
            strlcat(list, n.ssid, sizeof(list));
            count++;
        }
    }
    if (f) f.close();
    xSemaphoreGive(sdLock);

    portENTER_CRITICAL(&listMux);
    memcpy(networks, loaded, count * sizeof(Network));
    networkCount = count;
    strlcpy(networkNames, list, sizeof(networkNames));
    networkListVersion = networkListVersion + 1;
    portEXIT_CRITICAL(&listMux);

    Serial.printf("Wi-Fi: %d network(s) in %s\n", count, WIFI_LIST_FILE);
}

unsigned SiteServer::networkList(char *out, size_t len) {
    portENTER_CRITICAL(&listMux);
    strlcpy(out, networkNames, len);
    unsigned version = networkListVersion;
    portEXIT_CRITICAL(&listMux);
    return version;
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

int SiteServer::addPatient(const char *nome) {
    if (!sdMounted || nome == NULL) return -1;
    SessionStore store("", sdLock);
    char id[8] = "";
    int res = store.addPatient(nome, id);
    if (res > 0) {
        Serial.printf("Patient added: %s (%s)\n", nome, id);
        loadPatients();
    }
    return res;
}

int SiteServer::addNetwork(const char *ssid, const char *pass) {
    if (!sdMounted || ssid == NULL) return -1;

    char cleanSsid[33];
    char cleanPass[65];
    strlcpy(cleanSsid, ssid, sizeof(cleanSsid));
    strlcpy(cleanPass, pass ? pass : "", sizeof(cleanPass));
    for (char *p = cleanSsid; *p; p++) {
        if (*p == '\r' || *p == '\n') *p = ' ';
    }
    for (char *p = cleanPass; *p; p++) {
        if (*p == '\r' || *p == '\n') *p = ' ';
    }
    trim(cleanSsid);
    trim(cleanPass);
    if (cleanSsid[0] == '\0' || strchr(cleanSsid, ',') != NULL) return -1;

    xSemaphoreTake(sdLock, portMAX_DELAY);
    recoverWifiFileLocked();
    SD.mkdir("/wifi");

    String out = "ssid,senha\n";
    int count = 0;
    bool updated = false;

    File f = SD.open(WIFI_LIST_FILE, FILE_READ);
    if (f && !f.isDirectory()) {
        bool header = true;
        while (f.available()) {
            String line = f.readStringUntil('\n');
            if (header) { header = false; continue; }
            int comma = line.indexOf(',');
            if (comma <= 0) continue;
            char existingSsid[33];
            char existingPass[65];
            strlcpy(existingSsid, line.substring(0, comma).c_str(), sizeof(existingSsid));
            strlcpy(existingPass, line.substring(comma + 1).c_str(), sizeof(existingPass));
            trim(existingSsid);
            trim(existingPass);
            if (existingSsid[0] == '\0') continue;

            if (strcmp(existingSsid, cleanSsid) == 0) {
                if (!updated) {
                    out += String(cleanSsid) + "," + String(cleanPass) + "\n";
                    updated = true;
                    count++;
                }
            } else {
                out += String(existingSsid) + "," + String(existingPass) + "\n";
                count++;
            }
        }
    }
    if (f) f.close();

    if (!updated) {
        if (count >= WIFI_MAX_NETWORKS) {
            xSemaphoreGive(sdLock);
            return -2;
        }
        out += String(cleanSsid) + "," + String(cleanPass) + "\n";
    }

    const char *tmp = "/wifi/redes.tmp";
    File wf = SD.open(tmp, FILE_WRITE);
    bool ok = false;
    if (wf) {
        ok = (wf.print(out) == out.length());
        wf.close();
    }
    if (ok) {
        SD.remove(WIFI_LIST_FILE);
        ok = SD.rename(tmp, WIFI_LIST_FILE);
    }
    xSemaphoreGive(sdLock);

    if (!ok) return -1;
    Serial.printf("Wi-Fi %s: %s\n", updated ? "updated" : "added", cleanSsid);
    loadNetworks();
    return updated ? 2 : 1;
}

void SiteServer::connectTo(const char *ssid) {
    char text[48];
    snprintf(text, sizeof(text), "Conectando a %s...", ssid);
    portENTER_CRITICAL(&requestMux);
    strlcpy(requestedSsid, ssid, sizeof(requestedSsid));
    connectRequested = true;
    lastConnectFailed = false;
    portEXIT_CRITICAL(&requestMux);
    setText(text);
}

int SiteServer::wifiStatus() {
    portENTER_CRITICAL(&requestMux);
    bool pending = connectRequested;
    bool failed = lastConnectFailed;
    portEXIT_CRITICAL(&requestMux);

    if (!sdMounted) return -1;
    if (pending || connecting) return 0;
    if (failed) return -1;
    if (WiFi.status() == WL_CONNECTED) return 1;
    return -1;
}

static bool findNetwork(const char *ssid, Network &out) {
    bool found = false;
    portENTER_CRITICAL(&listMux);
    for (int i = 0; i < networkCount; i++) {
        if (strcmp(networks[i].ssid, ssid) == 0) {
            out = networks[i];
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&listMux);
    return found;
}

static void beginConnect(const Network &n) {
    char text[48];
    snprintf(text, sizeof(text), "Conectando a %s...", n.ssid);
    setText(text);
    led(false, false, true);                          // azul: conectando
    Serial.printf("Connecting to \"%s\"\n", n.ssid);

    strlcpy(currentSsid, n.ssid, sizeof(currentSsid));
    wasConnected = false;
    portENTER_CRITICAL(&requestMux);
    lastConnectFailed = false;
    portEXIT_CRITICAL(&requestMux);
    WiFi.disconnect();
    WiFi.begin(n.ssid, n.pass);
    connecting = true;
    connectStarted = millis();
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

static void onConnected() {
    connecting = false;
    wasConnected = true;
    MDNS.end();
    if (MDNS.begin(SITE_HOSTNAME)) {
        MDNS.addService("http", "tcp", 80);
    } else {
        Serial.println("mDNS failed: use the IP address.");
    }
    led(false, true, false);                          // verde: no Wi-Fi
    updateText();
    printAddress();

    // lembra a rede para conectar sozinho na próxima vez que ligar
    if (prefs.getString("ssid", "") != String(currentSsid)) prefs.putString("ssid", currentSsid);
}

// Trata pedidos da tela e o andamento da conexão. Chamada sempre pela tarefa.
static void wifiLoop() {
    if (connectRequested) {
        char ssid[33];
        portENTER_CRITICAL(&requestMux);
        strlcpy(ssid, requestedSsid, sizeof(ssid));
        connectRequested = false;
        portEXIT_CRITICAL(&requestMux);

        Network found;
        if (!findNetwork(ssid, found)) {
            portENTER_CRITICAL(&requestMux);
            lastConnectFailed = true;
            portEXIT_CRITICAL(&requestMux);
            setText("Rede nao esta no cartao");
        } else if (WiFi.status() == WL_CONNECTED && strcmp(currentSsid, ssid) == 0) {
            updateText();                             // já está nessa rede
        } else {
            beginConnect(found);
        }
    }

    if (connecting) {
        if (WiFi.status() == WL_CONNECTED) {
            onConnected();
        } else if (millis() - connectStarted > WIFI_TIMEOUT_MS) {
            connecting = false;
            portENTER_CRITICAL(&requestMux);
            lastConnectFailed = true;
            portEXIT_CRITICAL(&requestMux);
            WiFi.disconnect();
            led(true, false, true);                   // magenta: falhou
            char text[48];
            snprintf(text, sizeof(text), "Falha ao conectar em %s", currentSsid);
            setText(text);
            Serial.printf("Could not join \"%s\".\n", currentSsid);
            currentSsid[0] = '\0';
        }
    }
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
    loadNetworks();
    loadPatients();

    WiFi.persistent(false);                           // as senhas ficam só no cartão
    WiFi.setHostname(SITE_HOSTNAME);                  // antes de mode/begin
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);                             // páginas carregam mais rápido

    server.on("/", HTTP_GET, handleRoot);
    server.onNotFound(handleRequest);
    server.begin();

    prefs.begin("tela", false);
    String last = prefs.getString("ssid", "");
    Network savedNet;
    if (last.length() && findNetwork(last.c_str(), savedNet)) {
        beginConnect(savedNet);
    } else if (networkCount == 0) {
        led(true, false, true);
        setText("Sem redes no cartao");
    } else {
        led(false, true, true);                       // ciano: esperando escolher a rede
        setText("Escolha a rede e toque GETIP");
    }

    uint32_t lastLog = millis();
    for (;;) {
        server.handleClient();
        wifiLoop();

        // Linha de status a cada 30 s (endereço + memória)
        if (millis() - lastLog > 30000) {
            lastLog = millis();
            bool online = WiFi.status() == WL_CONNECTED;
            if (!connecting && wasConnected) {
                led(!online, online, false);
                if (online) updateText(); else setText("Wi-Fi caiu, reconectando");
            }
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
