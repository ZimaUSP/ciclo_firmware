/**
 * @file  current_sensor.cpp
 *
 * @brief Encoder class
 *
 * @author Thomaz Akira Furukawa <thomazakira@usp.br>
 *
 * @date 05/2022
 * 
 * @copyright MIT License
 */


#include "Memory.hpp"
#include <CicloTelaProtocol.h>
#include "config.hpp"

/*****************************************
 * Class Methods Bodies Definitions
 *****************************************/


Memory::Memory() {
    Preferences pref;
    const char* name_spc = ""; //default]
    this->name_spc = name_spc;
}

void Memory::change_namespace(const char *new_name_spc) {
    if(String(this->name_spc) == String(new_name_spc))  return;
    Preferences pref;
    this->name_spc = new_name_spc;
    pref.begin(this->name_spc, false);
    if(pref.isKey("old")) {
        this->old = pref.getInt("old", 0);
    }
    else {
        this->old = 0;
        pref.putInt("old", 0);
    }
    if(pref.isKey("next")) {
        int next = pref.getInt("next", 0);
		if (next >= this->old) {
			this->next = next;
		} else {
			this->next = this->old;
		}
    }
    else {
        this->next = this->old;
        pref.putInt("next", this->next);
    }
    pref.end();
}

const char *Memory::trackedNamespace(uint8_t mode) {
    // Não usa as filas antigas, que não têm associação com o paciente.
    if (mode == CT_MODE_NORMAL) return "ct_normal";
    if (mode == CT_MODE_RESISTIVO) return "ct_resistivo";
    return "ct_passivo";
}

int Memory::pending() const {
    return next - old;
}

void Memory::write(int* dataStore, const char* key, int size) {
    Preferences pref;
    pref.begin(this->name_spc, false);
    size_t len = pref.putBytes(key, (byte*)dataStore, sizeof(int)*size);
    Serial.print("Len: ");
    Serial.println(len);
    Serial.print("Size: ");
    Serial.println(size * sizeof(int));
    if(len != size * sizeof(int))
        Serial.println(" Deu ruim no int :( ");
    pref.end(); 
}

void Memory::read(int* dataRetrieve, const char* key) {
    Preferences pref;
    pref.begin(this->name_spc, false);
    pref.getBytes(key, dataRetrieve, pref.getBytesLength(key)); 
    pref.end();
}

void Memory::write(double* dataStore, const char* key, int size) {
    Preferences pref;
    pref.begin(this->name_spc, false);
    size_t len = pref.putBytes(key, (byte*)(dataStore), sizeof(double)*size);
    Serial.print("Len: ");
    Serial.println(len);
    Serial.print("Size: ");
    Serial.println(size * sizeof(double));
    if(len != size * sizeof(double))
        Serial.println(" Deu ruim no double :( ");
    pref.end();
}

void Memory::read(double* dataRetrieve, const char* key) {
    Preferences pref;
    pref.begin(this->name_spc, false);
    pref.getBytes(key, dataRetrieve, pref.getBytesLength(key)); 
    pref.end();
}

bool Memory::remove_old() {
    Preferences pref;
    if (old >= next || !pref.begin(this->name_spc, false) ||
        pref.putInt("old", old + 1) != sizeof(old)) return false;
    String str = String(this->old);
    pref.remove((str+"_values").c_str());
    pref.remove((str+"_tempo").c_str());
    pref.remove((str+"_req").c_str());
    old++;
    return true;
}

bool Memory::push(int* tempo, double* lista_values, int size, uint32_t requestId) {
    if (size <= 0 || pending() >= N_SESSIONS) return false;
    Preferences pref;
    if (!pref.begin(this->name_spc, false)) return false;
    String str = String(this->next);
    size_t timeBytes = sizeof(*tempo) * size;
    size_t valueBytes = sizeof(*lista_values) * size;
    if (pref.putUInt((str+"_req").c_str(), requestId) != sizeof(requestId) ||
        pref.putBytes((str+"_tempo").c_str(), tempo, timeBytes) != timeBytes ||
        pref.putBytes((str+"_values").c_str(), lista_values, valueBytes) != valueBytes ||
        pref.putInt("next", this->next + 1) != sizeof(this->next)) {
        return false;
    }
    this->next++;
    return true;
}

 String Memory::printalgo(int n){
    String str = String(n+this->old);
    return((str+"_values").c_str());
}

void Memory::get(int n, int* tempo, double* lista_values) {
    String str = String(n+this->old);
    read(lista_values, (str+"_values").c_str());
    read(tempo, (str+"_tempo").c_str());
}

void Memory::push_resistivo(int* tempo, double* lista_values, int size, uint32_t requestId) {
    change_namespace("resistivo");
    push(tempo, lista_values, size, requestId);
}

void Memory::push_normal(int* tempo, double* lista_values, int size, uint32_t requestId) {
    change_namespace("normal");
    push(tempo, lista_values, size, requestId);
}

void Memory::push_passivo(int* tempo, double* lista_values, int size, uint32_t requestId) {
    change_namespace("passivo");
    push(tempo, lista_values, size, requestId);
}

void Memory::get_resistivo(int n, int* tempo, double* lista_values) {
    change_namespace("resistivo");
    get(n, tempo, lista_values);
}
        
void Memory::get_normal(int n, int* tempo, double* lista_values) {
    change_namespace("normal");
    get(n, tempo, lista_values);
}
        
void Memory::get_passivo(int n, int* tempo, double* lista_values) {
    change_namespace("passivo");
    get(n, tempo, lista_values);
}

int Memory::get_saved_sessions_resistivo() {
    change_namespace("resistivo");
    return (this->next - this->old);
}
        
int Memory::get_saved_sessions_normal() {
    change_namespace("normal");
    return (this->next - this->old);
}
        
int Memory::get_saved_sessions_passivo() {
    change_namespace("passivo");
    return (this->next - this->old);
}

int Memory::size(int session_num) {
    Preferences pref;
    pref.begin(this->name_spc, false);
    String str = String(session_num);
    int size = pref.getBytesLength((str + "_tempo").c_str());
    size /= sizeof(int);
    pref.end();
    return size;
}

int Memory::size_resistivo(int session_num) {
    change_namespace("resistivo");
    return size(session_num);
}
        
int Memory::size_normal(int session_num) {
    change_namespace("normal");
    return size(session_num);
}
        
int Memory::size_passivo(int session_num) {
    change_namespace("passivo");
    return size(session_num);
}
