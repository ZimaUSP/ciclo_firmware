/**
 * @file  SessionStore.cpp
 *
 * @brief SessionStore Class: grava uma sessão nova no cartão microSD
 *
 * @date 12/2026
 */

#include "SessionStore.hpp"
#include <SD.h>

static const char *SESSION_HEADER = "tempo,rpm,velocidade,forcaAssistiva,forcaOpositora\n";
static const char *PATIENT_SESSIONS_HEADER = "numero,distancia,rpm,modo,data\n";
static const char *PATIENTS_HEADER = "nome,id,normal,resistivo,passivo\n";

SessionStore::SessionStore(const char *root, SemaphoreHandle_t mutex)
    : root(root), mutex(mutex) {}

void SessionStore::setMutex(SemaphoreHandle_t m) { mutex = m; }

String SessionStore::path(const char *rel) { return root + rel; }

void SessionStore::lock()   { if (mutex) xSemaphoreTake(mutex, portMAX_DELAY); }
void SessionStore::unlock() { if (mutex) xSemaphoreGive(mutex); }

// ---------------------------------------------------------------------
static bool writeAll(const String &p, const String &content) {
    File f = SD.open(p, FILE_WRITE);
    if (!f) return false;
    size_t n = f.print(content);
    f.close();
    return n == content.length();
}

static bool readExisting(const String &path, String &text) {
    if (!SD.exists(path)) return true;
    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) return false;
    size_t remaining = f.size();
    if (!text.reserve(remaining)) return false;
    // Stream::readString() espera o timeout no EOF, atrasando o ACK ao ciclo.
    char buffer[128];
    while (remaining > 0) {
        size_t chunk = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
        if (f.read(reinterpret_cast<uint8_t *>(buffer), chunk) != chunk ||
            !text.concat(buffer, chunk)) return false;
        remaining -= chunk;
    }
    return true;
}

static bool replaceFile(const String &file, const String &tmp, const String &content) {
    if (!writeAll(tmp, content)) {
        SD.remove(tmp);
        return false;
    }
    return (!SD.exists(file) || SD.remove(file)) && SD.rename(tmp, file);
}

// Campo i (0 = primeiro) de uma linha separada por vírgulas, sem espaços nas pontas
static String field(const String &line, int index) {
    int start = 0;
    for (int i = 0; i < index; i++) {
        start = line.indexOf(',', start);
        if (start < 0) return String();
        start++;
    }
    int end = line.indexOf(',', start);
    String f = end < 0 ? line.substring(start) : line.substring(start, end);
    f.trim();
    return f;
}

// Nome do jeito que pode ir para o CSV: sem ',' nem '"', sem espaços nas pontas
static String cleanName(const char *nome) {
    String n(nome);
    n.replace(',', ' ');
    n.replace('"', ' ');
    n.replace('\r', ' ');
    n.replace('\n', ' ');
    n.trim();
    return n;
}

static int modeColumn(const char *modo) {
    if (strcasecmp(modo, "Normal") == 0) return 2;
    if (strcasecmp(modo, "Resistivo") == 0) return 3;
    if (strcasecmp(modo, "Passivo") == 0) return 4;
    return -1;
}

// ---------------------------------------------------------------------
bool SessionStore::recoverLocked() {
    return recoverFile(path("/patients.csv"), path("/patients.tmp"));
}

bool SessionStore::recoverFile(const String &csv, const String &tmp) {
    if (!SD.exists(tmp)) return true;
    return SD.exists(csv) ? SD.remove(tmp) : SD.rename(tmp, csv);
}

bool SessionStore::rememberPatient(uint32_t requestId, const char *nome) {
    String name = cleanName(nome);
    if (!requestId || !name.length()) return false;
    lock();
    SD.mkdir(path("/requests"));
    String file = path("/requests/") + requestId + ".txt";
    String tmp = file + ".tmp";
    bool ok = !SD.exists(file) && replaceFile(file, tmp, name);
    unlock();
    return ok;
}

String SessionStore::patientFor(uint32_t requestId) {
    lock();
    String name;
    if (!readExisting(path("/requests/") + requestId + ".txt", name)) name = "";
    unlock();
    return name;
}

void SessionStore::forgetPatient(uint32_t requestId) {
    lock();
    String base = path("/requests/") + requestId;
    if (!SD.exists(base + ".result")) SD.remove(base + ".txt");
    unlock();
}

void SessionStore::recover() {
    lock();
    recoverLocked();
    unlock();
}

bool SessionStore::save(const char *nome, const char *modo, const char *data,
                        float distancia, float rpm,
                        const SessionRow *rows, int count,
                        char *idOut, int *numeroOut, uint32_t requestId) {
    int column = modeColumn(modo);
    String name = cleanName(nome);
    if (column < 0 || name.length() == 0 || count <= 0) return false;

    lock();
    if (!recoverLocked()) { unlock(); return false; }
    if (root.length()) SD.mkdir(root);
    SD.mkdir(path("/patients"));
    SD.mkdir(path("/sessions"));

    // 1. Paciente: procura o nome; se não achar, monta um id novo
    String patients;
    if (!readExisting(path("/patients.csv"), patients)) { unlock(); return false; }
    if (patients.length() == 0) patients = PATIENTS_HEADER;
    if (!patients.endsWith("\n")) patients += "\n";

    String id;
    long maxId = 0;                                 // maior id em hexadecimal
    int pos = patients.indexOf('\n') + 1;           // pula o cabeçalho
    while (pos > 0 && pos < (int)patients.length()) {
        int end = patients.indexOf('\n', pos);
        if (end < 0) end = patients.length();
        String line = patients.substring(pos, end);
        String lineName = field(line, 0);
        String lineId = field(line, 1);
        char *end2;
        long n = strtol(lineId.c_str(), &end2, 16);
        if (lineId.length() == 4 && *end2 == '\0' && n > maxId) maxId = n;
        if (id.length() == 0 && lineName.equalsIgnoreCase(name)) id = lineId;
        pos = end + 1;
    }

    bool newPatient = (id.length() == 0);
    if (newPatient) {
        if (requestId || maxId >= 0xFFFF) { unlock(); return false; }
        char hex[8];
        snprintf(hex, sizeof(hex), "%04lX", maxId + 1);
        id = hex;
    }

    // 2. Número da sessão
    String patientFile = path("/patients/") + id + ".csv";
    String patientTmp = patientFile + ".tmp";
    String sessionsList;
    if (!recoverFile(patientFile, patientTmp) || !readExisting(patientFile, sessionsList)) {
        unlock();
        return false;
    }
    String receipt = path("/requests/") + requestId + ".result";
    String reservation;
    if (requestId && !readExisting(receipt, reservation)) { unlock(); return false; }
    int reserved = field(reservation, 1).toInt();
    if (reservation.length() && (field(reservation, 0) != id || reserved <= 0)) {
        unlock();
        return false;
    }
    int numero = 1;
    int existingNumber = 0;
    int totals[5] = {};
    pos = sessionsList.indexOf('\n') + 1;
    while (pos > 0 && pos < (int)sessionsList.length()) {
        int end = sessionsList.indexOf('\n', pos);
        if (end < 0) end = sessionsList.length();
        String line = sessionsList.substring(pos, end);
        int n = field(line, 0).toInt();
        if (n >= numero) numero = n + 1;
        int mode = modeColumn(field(line, 3).c_str());
        if (n > 0 && mode >= 2) totals[mode]++;
        if (reserved > 0 && n == reserved) existingNumber = n;
        pos = end + 1;
    }
    if (reserved > 0) numero = reserved;

    // 3. Curva da sessão
    String sessionFile = path("/sessions/") + id + "_" + numero + ".csv";
    if (!reserved) {
        // Um arquivo já criado reserva o número mesmo antes de entrar no índice.
        while (SD.exists(sessionFile)) {
            sessionFile = path("/sessions/") + id + "_" + ++numero + ".csv";
        }
        if (requestId && (!writeAll(sessionFile, "") ||
            !replaceFile(receipt, receipt + ".tmp", id + "," + numero))) {
            unlock();
            return false;
        }
    }
    bool ok = true;
    if (!existingNumber || !SD.exists(sessionFile)) {
        File f = SD.open(sessionFile, FILE_WRITE);
        ok = f && f.print(SESSION_HEADER) == strlen(SESSION_HEADER);
        char line[96];
        for (int i = 0; ok && i < count; i++) {
            snprintf(line, sizeof(line), "%.2f,%.1f,%.1f,%.1f,%.1f\n",
                     rows[i].tempo, rows[i].rpm, rows[i].velocidade,
                     rows[i].forcaAssistiva, rows[i].forcaOpositora);
            ok = f.print(line) == strlen(line);
        }
        if (f) f.close();
    }

    // 4. Linha da sessão na lista do paciente
    if (ok && !existingNumber) {
        if (sessionsList.isEmpty()) sessionsList = PATIENT_SESSIONS_HEADER;
        if (!sessionsList.endsWith("\n")) sessionsList += "\n";
        char line[96];
        snprintf(line, sizeof(line), "%d,%.1f,%.0f,%s,%s\n",
                 numero, distancia, rpm, modo, data);
        sessionsList += line;
        ok = replaceFile(patientFile, patientTmp, sessionsList);
        totals[column]++;
    }

    // 5. patients.csv: contador do modo (+ o paciente, se for novo)
    if (ok) {
        if (newPatient) patients += name + "," + id + ",0,0,0\n";
        String updated;
        pos = 0;
        bool first = true;
        while (pos < (int)patients.length()) {
            int end = patients.indexOf('\n', pos);
            if (end < 0) end = patients.length();
            String line = patients.substring(pos, end);
            if (line.endsWith("\r")) line.remove(line.length() - 1);
            if (!first && field(line, 1).equalsIgnoreCase(id)) {
                String cols[5];
                for (int i = 0; i < 5; i++) cols[i] = field(line, i);
                for (int i = 2; i < 5; i++) cols[i] = String(totals[i]);
                line = cols[0] + "," + cols[1] + "," + cols[2] + "," + cols[3] + "," + cols[4];
            }
            if (line.length() || !first) updated += line + "\n";
            first = false;
            pos = end + 1;
        }
        String csv = path("/patients.csv");
        String tmp = path("/patients.tmp");
        ok = replaceFile(csv, tmp, updated);
    }
    unlock();

    if (ok) {
        if (idOut) strlcpy(idOut, id.c_str(), 8);
        if (numeroOut) *numeroOut = numero;
    }
    return ok;
}
