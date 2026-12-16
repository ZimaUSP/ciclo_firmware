/*
  test_sd_write - testa a gravação de sessões no cartão (SessionStore)

  Grava tudo dentro da pasta /teste do cartão, sem mexer nos dados de verdade:
    1. apaga /teste e cria um patients.csv com dois pacientes (0001 e 0002);
    2. grava uma sessão para "Maria Teste" (já existe) -> 0002, sessão 1;
    3. grava outra para "maria teste" (Resistivo)       -> 0002, sessão 2;
    4. grava uma para "test_paciente" (não existe)      -> cria 0003, sessão 1;
    5. mostra os arquivos e confere os resultados no Monitor Serial.
  Rode com o cartão na placa. No fim, apaga /teste se TUDO OK.

  Placa: "ESP32 Dev Module". Monitor Serial: 115200 baud.
*/

#include <SPI.h>
#include <SD.h>
#include <SessionStore.hpp>
#include <config.hpp>

SPIClass sdSPI(VSPI);
SessionStore store("/teste");
int failures = 0;

void check(bool ok, const char *what) {
    Serial.printf("%s  %s\n", ok ? "OK   " : "FALHA", what);
    if (!ok) failures++;
}

void removeTree(const String &path) {
    File dir = SD.open(path);
    if (!dir) return;
    if (dir.isDirectory()) {
        for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
            String child = path + "/" + f.name();
            bool isDir = f.isDirectory();
            f.close();
            if (isDir) removeTree(child); else SD.remove(child);
        }
        dir.close();
        SD.rmdir(path);
    } else {
        dir.close();
        SD.remove(path);
    }
}

String readFile(const char *path) {
    File f = SD.open(path);
    if (!f) return String("(nao existe)");
    String s = f.readString();
    f.close();
    return s;
}

void show(const char *path) {
    Serial.printf("----- %s\n%s", path, readFile(path).c_str());
}

void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.println("\ntest_sd_write: gravacao de sessoes em /teste");

    sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    if (!SD.begin(SD_CS, sdSPI, SD_FREQ)) {
        Serial.println("Cartao nao encontrado.");
        return;
    }

    removeTree("/teste");
    SD.mkdir("/teste");
    File p = SD.open("/teste/patients.csv", FILE_WRITE);
    p.print("nome,id,normal,resistivo,passivo\nAna Teste,0001,0,0,0\nMaria Teste,0002,0,0,0\n");
    p.close();

    // 100 pontos, como o ciclo grava
    static SessionRow rows[100];
    for (int i = 0; i < 100; i++) rows[i] = {i * 0.15f, 30.0f + i % 5, 0, 0, 0};

    char id[8]; int numero = 0;
    check(store.save("Maria Teste", "Normal", "08/12/2026", 0, 31, rows, 100, id, &numero)
          && String(id) == "0002" && numero == 1, "paciente existente -> 0002, sessao 1");
    check(store.save("maria teste", "Resistivo", "08/12/2026", 0, 0, rows, 100, id, &numero)
          && String(id) == "0002" && numero == 2, "mesmo nome (maiusculas diferentes) -> 0002, sessao 2");
    check(store.save("test_paciente", "Passivo", "08/12/2026", 0, 29, rows, 100, id, &numero)
          && String(id) == "0003" && numero == 1, "paciente novo -> cria 0003, sessao 1");

    String patients = readFile("/teste/patients.csv");
    check(patients.indexOf("Maria Teste,0002,1,1,0") >= 0, "contadores de 0002: normal 1, resistivo 1");
    check(patients.indexOf("test_paciente,0003,0,0,1") >= 0, "0003 incluido com passivo 1");
    check(!SD.exists("/teste/patients.tmp"), "sem patients.tmp sobrando");

    String s1 = readFile("/teste/sessions/0002_1.csv");
    int lines = 0;
    for (size_t i = 0; i < s1.length(); i++) if (s1[i] == '\n') lines++;
    check(lines == 101, "sessions/0002_1.csv com cabecalho + 100 linhas");

    show("/teste/patients.csv");
    show("/teste/patients/0002.csv");
    show("/teste/patients/0003.csv");
    Serial.printf("----- /teste/sessions/0002_1.csv (3 primeiras linhas)\n");
    int cut = 0;
    for (int n = 0; n < 3 && cut >= 0; n++) cut = s1.indexOf('\n', cut + 1);
    Serial.println(s1.substring(0, cut));

    if (failures == 0) {
        removeTree("/teste");
        Serial.println("\nTUDO OK (pasta /teste apagada)");
    } else {
        Serial.printf("\n%d FALHA(S) (pasta /teste mantida para conferir)\n", failures);
    }
}

void loop() {
}
