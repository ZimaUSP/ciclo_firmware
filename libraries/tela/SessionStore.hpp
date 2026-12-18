/**
 * @file  SessionStore.hpp
 *
 * @brief SessionStore Class: grava uma sessão nova no cartão microSD
 *
 * @date 12/2026
 *
 * save() faz, nesta ordem:
 *   1. Procura o nome em patients.csv. Se não achar, cria o paciente com um id
 *      novo: 4 dígitos hexadecimais, o maior id existente + 1 (ex.: 0008 -> 0009).
 *      Os ids crescem na ordem de criação dos pacientes.
 *   2. Número da sessão = maior "numero" em patients/<id>.csv + 1.
 *   3. Grava a curva em sessions/<id>_<numero>.csv (tempo,rpm,velocidade,
 *      forcaAssistiva,forcaOpositora).
 *   4. Acrescenta "numero,distancia,rpm,modo,data" em patients/<id>.csv.
 *      O número reservado para cada pedido fica em um recibo fora dos CSVs.
 *   5. Atualiza os contadores em patients.csv (e inclui o paciente, se novo).
 *      patients.csv é reescrito em patients.tmp e só então substitui o original;
 *      recover() termina a troca se a placa desligou no meio.
 *
 * Nomes com ',' ou '"' têm esses caracteres trocados por espaço (o site não aceita).
 */

#ifndef __SESSION_STORE_HPP__
#define __SESSION_STORE_HPP__

#include "Arduino.h"

struct SessionRow {
    float tempo;            // minutos
    float rpm;
    float velocidade;
    float forcaAssistiva;
    float forcaOpositora;
};

class SessionStore {
    private:
        String root;                    // "" = raiz do cartão; testes usam outra pasta
        SemaphoreHandle_t mutex;        // o mesmo do servidor do site (pode ser NULL)

        String path(const char *rel);
        void lock();
        void unlock();
        bool recoverLocked();
        bool recoverFile(const String &file, const String &tmp);

    public:
        SessionStore(const char *root = "", SemaphoreHandle_t mutex = NULL);

        void setMutex(SemaphoreHandle_t mutex);

        // Termina uma troca de patients.csv interrompida. save() já chama.
        void recover();
        bool rememberPatient(uint32_t requestId, const char *name);
        String patientFor(uint32_t requestId);
        void forgetPatient(uint32_t requestId);

        // modo: "Normal", "Resistivo" ou "Passivo". data: "DD/MM/AAAA".
        // Retorna false se não conseguiu gravar. idOut (>= 8 bytes) e numeroOut
        // recebem o id do paciente e o número da sessão gravada.
        bool save(const char *nome, const char *modo, const char *data,
                  float distancia, float rpm,
                  const SessionRow *rows, int count,
                  char *idOut = NULL, int *numeroOut = NULL, uint32_t requestId = 0);
};

#endif
