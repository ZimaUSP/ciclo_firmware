/*
  test_sd - confere o cartão microSD na placa

  Monta o cartão e lista a raiz, /patients e /sessions no Monitor Serial,
  avisando se falta algum arquivo que o site usa. Não grava nada no cartão.

  Placa: "ESP32 Dev Module". Monitor Serial: 115200 baud.
*/

#include <SPI.h>
#include <SD.h>
#include <config.hpp>

SPIClass sdSPI(VSPI);

void listDir(const char *path) {
    File dir = SD.open(path);
    if (!dir || !dir.isDirectory()) {
        Serial.printf("  %s  (pasta nao encontrada)\n", path);
        if (dir) dir.close();
        return;
    }
    Serial.printf("  %s\n", path);
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        Serial.printf("    %s%s  %u bytes\n", f.isDirectory() ? "[dir] " : "",
                      f.name(), (unsigned)f.size());
        f.close();
    }
    dir.close();
}

void setup() {
    Serial.begin(115200);
    Serial.println("\ntest_sd: cartao microSD");

    sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    if (!SD.begin(SD_CS, sdSPI, SD_FREQ) || SD.cardType() == CARD_NONE) {
        Serial.println("Cartao nao encontrado. Ele precisa ser FAT32 e estar no slot antes de ligar.");
        return;
    }
    Serial.printf("Cartao OK (%llu MB)\n",
                  (unsigned long long)(SD.cardSize() / (1024ULL * 1024ULL)));
    listDir("/");
    listDir("/patients");
    listDir("/sessions");

    const char *needed[] = {"/index.html.gz", "/patients.csv", "/sessions/base-session.csv"};
    for (const char *p : needed) {
        Serial.printf("%s %s\n", SD.exists(p) ? "OK   " : "FALTA", p);
    }
}

void loop() {
}
