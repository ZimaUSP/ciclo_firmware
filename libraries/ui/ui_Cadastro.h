// Tela de cadastro com teclado virtual (320x240)
// Usada para "Adicionar paciente" (nome) e "Adicionar rede" (SSID + senha).

#ifndef UI_CADASTRO_H
#define UI_CADASTRO_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// SCREEN: ui_Cadastro
extern void ui_Cadastro_screen_init(void);
extern void ui_Cadastro_screen_destroy(void);
extern lv_obj_t * ui_Cadastro;
extern lv_obj_t * ui_BtnCadastroVoltar;
extern lv_obj_t * ui_LabelCadastroVoltar;
extern lv_obj_t * ui_LabelCadastroTitulo;
extern lv_obj_t * ui_BtnCadastroSalvar;
extern lv_obj_t * ui_LabelCadastroSalvar;
extern lv_obj_t * ui_LabelCampo1;
extern lv_obj_t * ui_TaCampo1;
extern lv_obj_t * ui_LabelCampo2;
extern lv_obj_t * ui_TaCampo2;
extern lv_obj_t * ui_LabelCadastroStatus;
extern lv_obj_t * ui_Keyboard;

// Abre a tela configurada para rede Wi-Fi (modoRede = true) ou paciente (false)
void ui_Cadastro_abrir(bool modoRede);
void ui_Cadastro_focar(lv_obj_t * ta);
void ui_Cadastro_set_status(const char * msg);

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif
