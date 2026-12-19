// Tela de cadastro com teclado virtual (320x240)
// Usada para "Adicionar paciente" (nome) e "Adicionar rede" (SSID + senha).

#include "ui.h"

lv_obj_t * ui_Cadastro = NULL;
lv_obj_t * ui_BtnCadastroVoltar = NULL;
lv_obj_t * ui_LabelCadastroVoltar = NULL;
lv_obj_t * ui_LabelCadastroTitulo = NULL;
lv_obj_t * ui_BtnCadastroSalvar = NULL;
lv_obj_t * ui_LabelCadastroSalvar = NULL;
lv_obj_t * ui_LabelCampo1 = NULL;
lv_obj_t * ui_TaCampo1 = NULL;
lv_obj_t * ui_LabelCampo2 = NULL;
lv_obj_t * ui_TaCampo2 = NULL;
lv_obj_t * ui_LabelCadastroStatus = NULL;
lv_obj_t * ui_Keyboard = NULL;

static bool cadastroModoRede = false;

static void style_ta_focus(lv_obj_t * ta, bool active)
{
    if (ta == NULL) return;
    if (active) {
        lv_obj_add_state(ta, LV_STATE_FOCUSED);
        lv_obj_set_style_border_color(ta, lv_color_hex(0x3A3AF9), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(ta, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
    } else {
        lv_obj_clear_state(ta, LV_STATE_FOCUSED);
        lv_obj_set_style_border_color(ta, lv_color_hex(0xB0B0B0), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(ta, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    }
}

void ui_Cadastro_focar(lv_obj_t * ta)
{
    if (ta == NULL || ui_Keyboard == NULL) return;
    style_ta_focus(ui_TaCampo1, ta == ui_TaCampo1);
    style_ta_focus(ui_TaCampo2, ta == ui_TaCampo2);
    lv_keyboard_set_textarea(ui_Keyboard, ta);
}

void ui_Cadastro_set_status(const char * msg)
{
    if (ui_LabelCadastroStatus != NULL) {
        lv_label_set_text(ui_LabelCadastroStatus, msg ? msg : "");
    }
}

static void ui_event_BtnCadastroVoltar(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        cancelarCadastro(e);
    }
}

static void ui_event_BtnCadastroSalvar(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        salvarCadastro(e);
    }
}

static void ui_event_TaCampo1(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) {
        ui_Cadastro_focar(ui_TaCampo1);
    } else if (code == LV_EVENT_READY) {
        if (cadastroModoRede && ui_TaCampo2 != NULL) {
            ui_Cadastro_focar(ui_TaCampo2);
        } else {
            salvarCadastro(e);
        }
    }
}

static void ui_event_TaCampo2(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) {
        ui_Cadastro_focar(ui_TaCampo2);
    } else if (code == LV_EVENT_READY) {
        salvarCadastro(e);
    }
}

static void ui_event_Keyboard(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_CANCEL) {
        cancelarCadastro(e);
    }
}

void ui_Cadastro_screen_init(void)
{
    ui_Cadastro = lv_obj_create(NULL);
    lv_obj_clear_flag(ui_Cadastro, LV_OBJ_FLAG_SCROLLABLE);

    // Cabeçalho: Voltar | Título | Salvar
    ui_BtnCadastroVoltar = lv_btn_create(ui_Cadastro);
    lv_obj_set_size(ui_BtnCadastroVoltar, 64, 26);
    lv_obj_set_pos(ui_BtnCadastroVoltar, 4, 2);
    lv_obj_clear_flag(ui_BtnCadastroVoltar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(ui_BtnCadastroVoltar, lv_color_hex(0xFA0F1B), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(ui_BtnCadastroVoltar, 255, LV_PART_MAIN | LV_STATE_DEFAULT);

    ui_LabelCadastroVoltar = lv_label_create(ui_BtnCadastroVoltar);
    lv_obj_center(ui_LabelCadastroVoltar);
    lv_label_set_text(ui_LabelCadastroVoltar, "Voltar");
    lv_obj_set_style_text_font(ui_LabelCadastroVoltar, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);

    ui_LabelCadastroTitulo = lv_label_create(ui_Cadastro);
    lv_obj_set_align(ui_LabelCadastroTitulo, LV_ALIGN_TOP_MID);
    lv_obj_set_y(ui_LabelCadastroTitulo, 7);
    lv_label_set_text(ui_LabelCadastroTitulo, "Novo paciente");
    lv_obj_set_style_text_font(ui_LabelCadastroTitulo, &lv_font_montserrat_14, LV_PART_MAIN | LV_STATE_DEFAULT);

    ui_BtnCadastroSalvar = lv_btn_create(ui_Cadastro);
    lv_obj_set_size(ui_BtnCadastroSalvar, 64, 26);
    lv_obj_set_pos(ui_BtnCadastroSalvar, 252, 2);
    lv_obj_clear_flag(ui_BtnCadastroSalvar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(ui_BtnCadastroSalvar, lv_color_hex(0x1E9E4A), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(ui_BtnCadastroSalvar, 255, LV_PART_MAIN | LV_STATE_DEFAULT);

    ui_LabelCadastroSalvar = lv_label_create(ui_BtnCadastroSalvar);
    lv_obj_center(ui_LabelCadastroSalvar);
    lv_label_set_text(ui_LabelCadastroSalvar, "Salvar");
    lv_obj_set_style_text_font(ui_LabelCadastroSalvar, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);

    // Campo 1: Nome (paciente) ou SSID (rede)
    ui_LabelCampo1 = lv_label_create(ui_Cadastro);
    lv_obj_set_pos(ui_LabelCampo1, 6, 39);
    lv_label_set_text(ui_LabelCampo1, "Nome:");
    lv_obj_set_style_text_font(ui_LabelCampo1, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);

    ui_TaCampo1 = lv_textarea_create(ui_Cadastro);
    lv_obj_set_size(ui_TaCampo1, 260, 30);
    lv_obj_set_pos(ui_TaCampo1, 54, 32);
    lv_textarea_set_one_line(ui_TaCampo1, true);
    lv_textarea_set_max_length(ui_TaCampo1, 40);
    lv_textarea_set_placeholder_text(ui_TaCampo1, "Digite o nome");
    lv_obj_set_style_text_font(ui_TaCampo1, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_top(ui_TaCampo1, 5, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_bottom(ui_TaCampo1, 5, LV_PART_MAIN | LV_STATE_DEFAULT);

    // Campo 2: Senha (apenas no modo rede Wi-Fi)
    ui_LabelCampo2 = lv_label_create(ui_Cadastro);
    lv_obj_set_pos(ui_LabelCampo2, 6, 73);
    lv_label_set_text(ui_LabelCampo2, "Senha:");
    lv_obj_set_style_text_font(ui_LabelCampo2, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);

    ui_TaCampo2 = lv_textarea_create(ui_Cadastro);
    lv_obj_set_size(ui_TaCampo2, 260, 30);
    lv_obj_set_pos(ui_TaCampo2, 54, 66);
    lv_textarea_set_one_line(ui_TaCampo2, true);
    lv_textarea_set_max_length(ui_TaCampo2, 64);
    lv_textarea_set_placeholder_text(ui_TaCampo2, "Senha da rede");
    lv_obj_set_style_text_font(ui_TaCampo2, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_top(ui_TaCampo2, 5, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_bottom(ui_TaCampo2, 5, LV_PART_MAIN | LV_STATE_DEFAULT);

    // Linha de status / erro (acima do teclado)
    ui_LabelCadastroStatus = lv_label_create(ui_Cadastro);
    lv_obj_set_align(ui_LabelCadastroStatus, LV_ALIGN_TOP_MID);
    lv_obj_set_y(ui_LabelCadastroStatus, 97);
    lv_label_set_text(ui_LabelCadastroStatus, "");
    lv_obj_set_style_text_font(ui_LabelCadastroStatus, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(ui_LabelCadastroStatus, lv_color_hex(0xE53935), LV_PART_MAIN | LV_STATE_DEFAULT);

    // Teclado virtual (metade inferior da tela 320x240)
    ui_Keyboard = lv_keyboard_create(ui_Cadastro);
    lv_obj_set_size(ui_Keyboard, 320, 128);
    lv_obj_set_align(ui_Keyboard, LV_ALIGN_BOTTOM_MID);
    lv_keyboard_set_popovers(ui_Keyboard, false);
    lv_obj_set_style_text_font(ui_Keyboard, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_add_event_cb(ui_BtnCadastroVoltar, ui_event_BtnCadastroVoltar, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(ui_BtnCadastroSalvar, ui_event_BtnCadastroSalvar, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(ui_TaCampo1, ui_event_TaCampo1, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(ui_TaCampo2, ui_event_TaCampo2, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(ui_Keyboard, ui_event_Keyboard, LV_EVENT_ALL, NULL);

    ui_Cadastro_focar(ui_TaCampo1);
}

void ui_Cadastro_abrir(bool modoRede)
{
    if (ui_Cadastro == NULL) {
        ui_Cadastro_screen_init();
    }
    cadastroModoRede = modoRede;

    lv_textarea_set_text(ui_TaCampo1, "");
    lv_textarea_set_text(ui_TaCampo2, "");
    ui_Cadastro_set_status("");
    lv_keyboard_set_mode(ui_Keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);

    if (modoRede) {
        lv_label_set_text(ui_LabelCadastroTitulo, "Nova rede Wi-Fi");
        lv_label_set_text(ui_LabelCampo1, "SSID:");
        lv_obj_set_y(ui_LabelCampo1, 39);
        lv_obj_set_y(ui_TaCampo1, 32);
        lv_textarea_set_max_length(ui_TaCampo1, 32);
        lv_textarea_set_placeholder_text(ui_TaCampo1, "Nome da rede");

        lv_obj_clear_flag(ui_LabelCampo2, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_TaCampo2, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(ui_LabelCadastroTitulo, "Novo paciente");
        lv_label_set_text(ui_LabelCampo1, "Nome:");
        lv_obj_set_y(ui_LabelCampo1, 55);
        lv_obj_set_y(ui_TaCampo1, 48);
        lv_textarea_set_max_length(ui_TaCampo1, 40);
        lv_textarea_set_placeholder_text(ui_TaCampo1, "Nome do paciente");

        lv_obj_add_flag(ui_LabelCampo2, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui_TaCampo2, LV_OBJ_FLAG_HIDDEN);
    }

    ui_Cadastro_focar(ui_TaCampo1);
    _ui_screen_change(&ui_Cadastro, LV_SCR_LOAD_ANIM_FADE_ON, 50, 0, &ui_Cadastro_screen_init);
}

void ui_Cadastro_screen_destroy(void)
{
    if (ui_Cadastro) lv_obj_del(ui_Cadastro);

    ui_Cadastro = NULL;
    ui_BtnCadastroVoltar = NULL;
    ui_LabelCadastroVoltar = NULL;
    ui_LabelCadastroTitulo = NULL;
    ui_BtnCadastroSalvar = NULL;
    ui_LabelCadastroSalvar = NULL;
    ui_LabelCampo1 = NULL;
    ui_TaCampo1 = NULL;
    ui_LabelCampo2 = NULL;
    ui_TaCampo2 = NULL;
    ui_LabelCadastroStatus = NULL;
    ui_Keyboard = NULL;
}
