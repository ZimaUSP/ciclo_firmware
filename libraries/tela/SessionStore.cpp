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
static String readAll(const String &p) {
    File f = SD.open(p, FILE_READ);
    if (!f) return String();
    String s = f.readString();
    f.close();
    return s;
}

static bool writeAll(const String &p, const String &content) {
    File f = SD.open(p, FILE_WRITE);
    if (!f) return false;
    size_t n = f.print(content);
    f.close();
    return n == content.length();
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
void SessionStore::recoverLocked() {
    String csv = path("/patients.csv");
    String tmp = path("/patients.tmp");
    if (SD.exists(tmp)) {
        if (SD.exists(csv)) SD.remove(tmp);      // a troca não começou: descarta o tmp
        else SD.rename(tmp, csv);               // desligou entre apagar e renomear
    }
}

void SessionStore::recover() {
    lock();
    recoverLocked();
    unlock();
}

bool SessionStore::save(const char *nome, const char *modo, const char *data,
                        float distancia, float rpm,
                        const SessionRow *rows, int count,
                        char *idOut, int *numeroOut) {
    int column = modeColumn(modo);
    String name = cleanName(nome);
    if (column < 0 || name.length() == 0 || count <= 0) return false;

    lock();
    recoverLocked();
    if (root.length()) SD.mkdir(root);
    SD.mkdir(path("/patients"));
    SD.mkdir(path("/sessions"));

    // 1. Paciente: procura o nome; se não achar, monta um id novo
    String patients = readAll(path("/patients.csv"));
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
        if (maxId >= 0xFFFF) { unlock(); return false; }    // acabaram os ids
        char hex[8];
        snprintf(hex, sizeof(hex), "%04lX", maxId + 1);
        id = hex;
    }

    // 2. Número da sessão
    String patientFile = path("/patients/") + id + ".csv";
    String sessionsList = readAll(patientFile);
    int numero = 1;
    pos = sessionsList.indexOf('\n') + 1;
    while (pos > 0 && pos < (int)sessionsList.length()) {
        int end = sessionsList.indexOf('\n', pos);
        if (end < 0) end = sessionsList.length();
        int n = field(sessionsList.substring(pos, end), 0).toInt();
        if (n >= numero) numero = n + 1;
        pos = end + 1;
    }

    // 3. Curva da sessão
    String sessionFile = path("/sessions/") + id + "_" + numero + ".csv";
    File f = SD.open(sessionFile, FILE_WRITE);
    bool ok = (bool)f;
    if (ok) {
        f.print(SESSION_HEADER);
        char line[96];
        for (int i = 0; i < count; i++) {
            snprintf(line, sizeof(line), "%.2f,%.1f,%.1f,%.1f,%.1f\n",
                     rows[i].tempo, rows[i].rpm, rows[i].velocidade,
                     rows[i].forcaAssistiva, rows[i].forcaOpositora);
            f.print(line);
        }
        f.close();
    }

    // 4. Linha da sessão na lista do paciente
    if (ok) {
        bool exists = SD.exists(patientFile);
        File p = SD.open(patientFile, exists ? FILE_APPEND : FILE_WRITE);
        ok = (bool)p;
        if (ok) {
            if (!exists) p.print(PATIENT_SESSIONS_HEADER);
            else if (sessionsList.length() && !sessionsList.endsWith("\n")) p.print("\n");
            char line[96];
            const char *modeName = column == 2 ? "Normal" : column == 3 ? "Resistivo" : "Passivo";
            snprintf(line, sizeof(line), "%d,%.1f,%.0f,%s,%s\n", numero, distancia, rpm, modeName, data);
            p.print(line);
            p.close();
        }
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
                cols[column] = String(cols[column].toInt() + 1);
                line = cols[0] + "," + cols[1] + "," + cols[2] + "," + cols[3] + "," + cols[4];
            }
            if (line.length() || !first) updated += line + "\n";
            first = false;
            pos = end + 1;
        }
        String csv = path("/patients.csv");
        String tmp = path("/patients.tmp");
        ok = writeAll(tmp, updated);
        if (ok) {
            SD.remove(csv);
            ok = SD.rename(tmp, csv);
        }
    }
    unlock();

    if (ok) {
        if (idOut) strlcpy(idOut, id.c_str(), 8);
        if (numeroOut) *numeroOut = numero;
    }
    return ok;
}

int SessionStore::addPatient(const char *nome, char *idOut) {
    String name = cleanName(nome);
    if (name.length() == 0) return -1;

    lock();
    recoverLocked();
    if (root.length()) SD.mkdir(root);
    SD.mkdir(path("/patients"));

    String patients = readAll(path("/patients.csv"));
    if (patients.length() == 0) patients = PATIENTS_HEADER;
    if (!patients.endsWith("\n")) patients += "\n";

    String existingId;
    long maxId = 0;
    int pos = patients.indexOf('\n') + 1;
    while (pos > 0 && pos < (int)patients.length()) {
        int end = patients.indexOf('\n', pos);
        if (end < 0) end = patients.length();
        String line = patients.substring(pos, end);
        String lineName = field(line, 0);
        String lineId = field(line, 1);
        char *end2;
        long n = strtol(lineId.c_str(), &end2, 16);
        if (lineId.length() == 4 && *end2 == '\0' && n > maxId) maxId = n;
        if (existingId.length() == 0 && lineName.equalsIgnoreCase(name)) existingId = lineId;
        pos = end + 1;
    }

    if (existingId.length() > 0) {
        String patientFile = path("/patients/") + existingId + ".csv";
        if (!SD.exists(patientFile)) {
            writeAll(patientFile, PATIENT_SESSIONS_HEADER);
        }
        unlock();
        if (idOut) strlcpy(idOut, existingId.c_str(), 8);
        return 0;
    }

    if (maxId >= 0xFFFF) { unlock(); return -1; }
    char hex[8];
    snprintf(hex, sizeof(hex), "%04lX", maxId + 1);
    String id(hex);

    // Cria /patients/<id>.csv com cabeçalho para o site abrir sem erro antes da 1a sessão
    String patientFile = path("/patients/") + id + ".csv";
    bool ok = writeAll(patientFile, PATIENT_SESSIONS_HEADER);

    if (ok) {
        patients += name + "," + id + ",0,0,0\n";
        String csv = path("/patients.csv");
        String tmp = path("/patients.tmp");
        ok = writeAll(tmp, patients);
        if (ok) {
            SD.remove(csv);
            ok = SD.rename(tmp, csv);
        }
    }
    unlock();

    if (ok && idOut) strlcpy(idOut, id.c_str(), 8);
    return ok ? 1 : -1;
}
