#include "Encoder.hpp"
#include "H_bridge_controller.hpp"
#include "current_sensor.hpp"
#include "PID.hpp"
#include "config.hpp"
#include "Button.hpp"
#include "Joystick.hpp"
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <SimpleTimer.h>

#include <WiFi.h>
#include <WiFiManager.h>

#include "soc/sens_reg.h" // needed for manipulating ADC2 control register
#include "Memory.hpp"
#include "TelaLink.hpp"

enum class Sentido { Padrao, Inverso };

//******CONSTRUCTOR******//

LiquidCrystal_I2C lcd(0x27, 16, 2);  // LCD lib
SimpleTimer lcd_timer; // Absolute time of the session
SimpleTimer rpmTime; // Timer used for PID
TaskHandle_t TaskWifiHandle;

//******OBJECTS******//
Encoder* encoder;
H_bridge_controller* motorController;
Button* btn;
PID* PID_vel;
PID* PID_resistance;
Joystick* joy;
Memory* saved;
current_sensor *cur;

//******GLOBAL VARIABLES******//

// Time
unsigned long current_t;
unsigned long last_t;
unsigned long delta_t;
unsigned long previous_time = 0; // passivo
unsigned long previous_time_register = 0;

// Gears relation
double gear_encoder;
double gear_pedal;

// Control
double current_pulses;
double last_pulses;
double delta_pulses;
double delta_ciclos;
float actual_rpm;
int goal_rpm;
double output;
char STATE = STAND_BY;
double revolutions;
bool joystick_check = true;

// Resistivo
double t0, torque, torque_max, torque_min, torque_med;
float acs;
char t[10];
int offset, pot, sum, i, contador, pwm_motor;
int resistance_level = 0;
double t_Duration = 0.5;
int n_sessions;
double lista_values[MAX_SAMPLES];
int tempo[MAX_SAMPLES];
int sample_t_register = 0;

//passivo
#define SPASM_TELEMETRY_ENABLED 1
int duration_register;
const unsigned long EsperaEspasmo  = 3000;   // ignora a aceleração inicial
const unsigned long TempoEspasmo = 300;    // condição precisa durar isso
const float DesvioFreqEspasmo  = 0.40;       // desvio de 40% do alvo
const float SPASM_CURRENT_DELTA  = 1.0;        // A acima da linha de base
const float SPASM_BASELINE_ALPHA = 0.02;       // média móvel lenta da corrente
bool Espasmo = false;


// Parametros para joystick
uint32_t adc_register;
uint32_t wifi_register;

// Configuracao do Wi-Fi
WiFiManager wm;

// Comando recebido da tela
TelaSessionCommand activeCmd = {};

// Retorno do modo resistivo
const int RES_COMPLETED  = 0;
const int RES_ABORTED    = 1;
const int RES_CAL_FAILED = 2;

//******FUNCTIONS******//

void lcdPrintLine(uint8_t row, const char *text) {
  char buf[17];
  size_t n = text ? strlen(text) : 0;
  if (n > 16) n = 16;
  if (n > 0) memcpy(buf, text, n);
  memset(buf + n, ' ', 16 - n);
  buf[16] = '\0';
  lcd.setCursor(0, row);
  lcd.print(buf);
}

void conectarWiFi() {
  Serial.println("Conectando ao Wi-Fi...");
  WiFi.mode(WIFI_STA);
  bool res = wm.autoConnect("CicloErgometro");

  if (!res) {
    Serial.println("Falha ao conectar");
    ESP.restart(); // reseta o esp caso nao tenha sido possivel conectar
  } else {
    Serial.println("Conectado!");
    telaLinkBegin();
    telaLinkSendPending(saved); // Envia sessoes salvas para a tela
  }

  Serial.println("");
  Serial.print("Rede: ");
  Serial.println(WiFi.SSID());
  Serial.print("Endereco de IP: ");
  Serial.println(WiFi.localIP());
}

void resetWifi() { // reseta as informacoes de wifi salvas
  Serial.println("Resetando o wifi");
  wm.resetSettings();
}

void TaskWifiCode(void * pvParameters) {
  (void)pvParameters;
  Serial.print("TaskWifi running on core ");
  Serial.println(xPortGetCoreID());

  conectarWiFi();

  while (true) {
    if (WiFi.status() == WL_CONNECTED) {
      telaLinkBegin();
    }
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

void inicializaComponentes() {
  encoder = new Encoder(a_pin, b_pin, 0, Nominal_pulses, Mode);
  encoder->init();

  motorController = new H_bridge_controller(r_pin, l_pin, PWM_frequency_channel, PWM_resolution_channel, R_channel, L_channel);
  motorController->init();

  PID_vel = new PID(kp, ki, kd, wind_up_saturation);
  PID_resistance = new PID(resistive_kp, resistive_ki, 0, resistive_integral_limit, -resistive_pid_adjustment_limit, resistive_pid_adjustment_limit);

  last_t = millis();
  last_pulses = encoder->getPulses();

  btn = new Button(btn_pin, 2);
  btn->init();

  lcd.init();
  lcd.noBacklight();
  last_t = millis();

  joy = new Joystick(pot_pin, adc_register, wifi_register);
  cur = new current_sensor(acs_pin, 18, 20);
  cur->init();
  saved = new Memory();
}

// Control to avoid Overflow
bool resetEncoderIfExceedsLimit() {
  if (current_pulses > MAX_ENCODER_VALUE || current_pulses < -MAX_ENCODER_VALUE) {
    Serial.println("\n encoder pulses reset");
    encoder->setPulses(0);
    last_pulses = 0;
    return true;
  }
  return false;
}

double pulsosNoSentido(double deltaPulsos, Sentido sentido) {
  return sentido == Sentido::Inverso ? -deltaPulsos : deltaPulsos;
}

// PID control
void controlMotorSpeedWithPID(Sentido sentido) {
  output = PID_vel->computePID(actual_rpm, goal_rpm, 0.5);

  if (output < 0) {
    output = max(output, -(double)passive_pid_output_limit);
    if (sentido == Sentido::Inverso) {
      motorController->Set_L(-output);
    } else {
      motorController->Set_R(-output);
    }
  } else {
    output = min(output, (double)passive_pid_output_limit);
    if (sentido == Sentido::Inverso) {
      motorController->Set_R(output);
    } else {
      motorController->Set_L(output);
    }
  }
}

void reset() {
  ESP.restart();
}

// Limpa o estado da sessão e volta para STAND_BY sem reiniciar a ESP (mantém Wi-Fi/ESP-NOW)
void resetSessionState() {
  motorController->Set_L(0);
  motorController->Set_R(0);
  PID_vel->reset();
  PID_resistance->reset();
  encoder->setPulses(0);
  current_pulses = 0;
  last_pulses = 0;
  delta_pulses = 0;
  actual_rpm = 0;
  output = 0;
  pwm_motor = 0;
  torque = 0;
  acs = 0;
  contador = 0;
  previous_time = 0;
  previous_time_register = 0;
  Espasmo = false;
  activeCmd = {};
  STATE = STAND_BY;
}

void printTime() {
  lcd.setCursor(0, 0);
  lcd.print("Duration: ");
  sprintf(t, "%02d", lcd_timer.getMinutes());
  lcd.print(t);
  lcd.print(":");
  sprintf(t, "%02d", lcd_timer.getSeconds());
  lcd.print(t);
}

// Implementacao do modo passivo, com deteccao de espasmo
// Retorna false se a sessao foi cancelada pela tela
bool passivo(Sentido sentido) {
  contador = 0;
  previous_time = 0;
  previous_time_register = 0;
  Espasmo = false;

  for (int idx = 0; idx < MAX_SAMPLES; idx++) {
    lista_values[idx] = 3.0;
    tempo[idx] = 3;
  }

  // Zero do sensor de corrente, com o motor parado
  motorController->Set_L(0);
  motorController->Set_R(0);
  delay(200);

  float current_zero = 0;
  for (int k = 0; k < 16; k++) {
    if (telaLinkAbortRequested()) {
      return false;
    }
    current_zero += cur->get_current();
    delay(10);
  }
  current_zero /= 16; // corrente de repouso lida (media) (ref)

  float current_baseline = 0;      // corrente típica aprendida durante a sessão
  bool baseline_ready = false;     // ja recebeu algum valor
  unsigned long suspect_since = 0; // 0 = nenhuma condição suspeita em curso
  unsigned long session_start = millis();

  last_pulses = encoder->getPulses();
  lcd_timer.reset();
  rpmTime.reset();
  PID_vel->reset();

  while (!lcd_timer.isReady()) {
    if (telaLinkAbortRequested()) {
      motorController->Set_L(0);
      motorController->Set_R(0);
      return false;
    }

    double dt = rpmTime.getTimePassed() - previous_time;
    double dt_register = rpmTime.getTimePassed() - previous_time_register;
    if (dt > sample_t) {
      current_pulses = encoder->getPulses();
      delta_pulses = pulsosNoSentido(current_pulses - last_pulses, sentido);
      double revolutions = delta_pulses / pulses_per_rev;
      actual_rpm = revolutions * (60000 / dt);

      previous_time = rpmTime.getTimePassed();

      int local_sample_t_register = duration_register / 100;
      if (dt_register > local_sample_t_register) {
        if (contador < MAX_SAMPLES) {
          lista_values[contador] = actual_rpm;
          tempo[contador] = lcd_timer.getTimePassed();
          contador++;
        }
        previous_time_register = rpmTime.getTimePassed();
      }

      last_pulses = current_pulses;

      controlMotorSpeedWithPID(sentido);

      // ---- Deteccao de espasmo ----
      unsigned long now = millis();
      float i_motor = fabs(cur->get_current() - current_zero);
      bool warm = now - session_start > EsperaEspasmo;
      bool saturated = fabs(output) >= passive_pid_output_limit;

      // Travou: RPM caiu muito E (corrente acima do normal OU PID no limite)
      bool travou = actual_rpm < goal_rpm * (1.0 - DesvioFreqEspasmo) &&
                    (saturated || (baseline_ready && i_motor > current_baseline + SPASM_CURRENT_DELTA));
      // Empurrou: RPM subiu muito acima do alvo
      bool empurrou = actual_rpm > goal_rpm * (1.0 + DesvioFreqEspasmo);
      bool suspeito = warm && (travou || empurrou);

#if SPASM_TELEMETRY_ENABLED
      static int telem_count = 0;
      // imprime 1 a cada 5 amostras, e só se houver espaço no buffer (não bloqueia)
      if (++telem_count >= 5 && Serial.availableForWrite() >= 80) {
        telem_count = 0;
        Serial.printf("rpm:%.1f,alvo:%d,pwm:%.1f,corrente:%.2f,base:%.2f,suspeito:%d\n",
                      actual_rpm, goal_rpm, output, i_motor, current_baseline, suspeito ? 1 : 0);
      }
#endif

      if (suspeito) {
        if (suspect_since == 0) suspect_since = now;
        if (now - suspect_since >= TempoEspasmo) {
          Espasmo = true;
          break;  // encerra a sessão
        }
      } else {
        suspect_since = 0;
        // Só aprende a linha de base em pedalada normal
        if (warm) {
          if (!baseline_ready) {
            current_baseline = i_motor;
            baseline_ready = true;
          } else {
            current_baseline += SPASM_BASELINE_ALPHA * (i_motor - current_baseline);
          }
        }
      }
    }

    printTime();
  }

  // Desliga o motor antes de qualquer outra coisa
  motorController->Set_L(0);
  motorController->Set_R(0);

  if (Espasmo) {
    Serial.println("ESPASMO DETECTADO - sessao interrompida (nao salva)");
    lcd.clear();
    lcdPrintLine(0, "Espasmo!");
    lcdPrintLine(1, "Sessao parada");
    delay(1500);
    return false;
  }

  saved->push_passivo(tempo, lista_values, contador);
  return true;
}

// Implementation resistivo mode
void disableResistance() {
  motorController->Set_R(0);
  PID_resistance->reset();
  pwm_motor = 0;
}

int resistivo(uint32_t request_id, Sentido sentido) {
  contador = 0;
  for (int idx = 0; idx < MAX_SAMPLES; idx++) {
    lista_values[idx] = 3.0;
    tempo[idx] = 3;
  }
  disableResistance();

  const float target_torque = RESISTIVE_TORQUE_LEVELS[resistance_level];
  const int base_pwm = RESISTIVE_BASE_PWM[resistance_level];
  // Allow feedback to cancel all feed-forward, retaining the tested upper correction.
  PID_resistance->setOutputLimits(-base_pwm, min(resistive_pid_adjustment_limit, resistive_pwm_limit - base_pwm));
  lcd.clear();
  lcdPrintLine(0, "Calibrando zero");

  // Aguarda estabilizacao e checa se cancelou
  for (int w = 0; w < 50; w++) {
    if (telaLinkAbortRequested()) {
      disableResistance();
      return RES_ABORTED;
    }
    delay(10);
  }

  float current_zero = 0;
  float minimum_current = acs_max_amp;
  float maximum_current = -acs_max_amp;
  const int calibration_pulses = encoder->getPulses();
  bool zero_valid = true;
  for (int s = 0; s < 16; s++) {
    if (telaLinkAbortRequested()) {
      disableResistance();
      return RES_ABORTED;
    }
    float reading = cur->get_current();
    if (!isfinite(reading) || abs(reading) > acs_max_amp || encoder->getPulses() != calibration_pulses) {
      zero_valid = false;
    }
    minimum_current = min(minimum_current, reading);
    maximum_current = max(maximum_current, reading);
    current_zero += reading;
    delay(10);
  }
  current_zero /= 16;

  if (!zero_valid || maximum_current - minimum_current > resistive_zero_max_spread) {
    disableResistance();
    torque_max = torque_min = torque_med = 0;
    lcd.clear();
    lcdPrintLine(0, "Falha zero");
    Serial.println("Resistivo: zero calibration failed; keep mechanism stationary and retry.");
    telaLinkRespondStart(request_id, CT_START_CAL_FAILED);
    delay(1500);
    return RES_CAL_FAILED;
  }

  if (telaLinkAbortRequested()) {
    disableResistance();
    return RES_ABORTED;
  }

  // Avisa a tela que a sessao comecou
  telaLinkRespondStart(request_id, CT_START_OK);

  lcd.clear();
  lcd_timer.reset();
  acs = 0;

  unsigned long last_control_time = millis();
  unsigned long last_display_time = 0;
  unsigned long last_register_time = last_control_time;
  unsigned long last_forward_motion_time = 0;
  double previous_resistive_pulses = encoder->getPulses();
  int forward_motion_samples = 0;
  bool torque_filter_ready = false;
  bool current_valid = false;
  bool moving_forward = false;
  double pulse_change = 0;
  float raw_current = current_zero;
  torque = 0;

  Serial.print("Resistivo current zero:");
  Serial.println(current_zero, 3);

  while (!lcd_timer.isReady()) {
    if (telaLinkAbortRequested()) {
      disableResistance();
      return RES_ABORTED;
    }

    unsigned long now = millis();

    if (now - last_control_time >= resistive_control_interval) {
      last_control_time = now;

      double pulses = encoder->getPulses();
      pulse_change = pulses - previous_resistive_pulses;
      previous_resistive_pulses = pulses;
      const double session_pulses = pulsosNoSentido(pulse_change, sentido) * resistive_forward_sign;
      bool reverse_motion = session_pulses < 0;

      if (session_pulses > 0) {
        if (forward_motion_samples < resistive_motion_samples) {
          forward_motion_samples++;
        }
        last_forward_motion_time = now;
      } else if (reverse_motion) {
        forward_motion_samples = 0;
      }

      raw_current = cur->get_current();
      acs = raw_current - current_zero;
      float measured_torque = cur->get_torque_magnitude(acs);
      current_valid = isfinite(raw_current) && isfinite(acs) && abs(raw_current) <= acs_max_amp && abs(acs) <= acs_max_amp;
      moving_forward = forward_motion_samples >= resistive_motion_samples && now - last_forward_motion_time <= resistive_stop_timeout;

      if (current_valid) {
        if (!torque_filter_ready) {
          torque = measured_torque;
          torque_filter_ready = true;
        } else {
          torque += resistive_torque_filter_alpha * (measured_torque - torque);
        }
      }

      if (!current_valid || reverse_motion) {
        forward_motion_samples = 0;
        torque_filter_ready = false;
        disableResistance();
      } else if (moving_forward) {
        output = PID_resistance->computePID(torque, target_torque, resistive_torque_tolerance);
        int requested_pwm = constrain(base_pwm + (int)output, 0, resistive_pwm_limit);
        if (requested_pwm > pwm_motor) {
          pwm_motor = min(requested_pwm, pwm_motor + resistive_pwm_step_up);
        } else {
          pwm_motor = max(requested_pwm, pwm_motor - resistive_pwm_step_down);
        }
        if (sentido == Sentido::Inverso) {
          motorController->Set_L(pwm_motor);
        } else {
          motorController->Set_R(pwm_motor);
        }
      } else {
        if (now - last_forward_motion_time > resistive_stop_timeout) {
          forward_motion_samples = 0;
        }
        disableResistance();
      }

      if (current_valid && now - last_register_time >= (unsigned long)sample_t_register && contador < MAX_SAMPLES) {
        lista_values[contador] = torque;
        tempo[contador] = lcd_timer.getTimePassed();
        contador++;
        last_register_time = now;
      }
    }

    if (now - last_display_time >= 200) {
      printTime();
      lcd.setCursor(0, 1);
      lcd.print("T:");
      lcd.print(torque, 2);
      lcd.print(" P:");
      lcd.print(pwm_motor);
      lcd.print("   ");
#if RESISTIVE_TELEMETRY_ENABLED
      Serial.print("Resistivo target:");
      Serial.print(target_torque, 3);
      Serial.print(", torque:");
      Serial.print(torque, 3);
      Serial.print(", current:");
      Serial.print(acs, 3);
      Serial.print(", raw_current:");
      Serial.print(raw_current, 3);
      Serial.print(", pwm:");
      Serial.print(pwm_motor);
      Serial.print(", moving:");
      Serial.print(moving_forward ? 1 : 0);
      Serial.print(", pulses:");
      Serial.println(pulse_change);
#endif
      last_display_time = now;
    }
  }

  disableResistance();
  saved->push_resistivo(tempo, lista_values, contador);
  delay(200);
  if (contador > 0) {
    torque_max = lista_values[0];
    torque_min = lista_values[0];
    double soma = 0.0;

    for (int idx = 0; idx < contador; idx++) {
      if (lista_values[idx] > torque_max) torque_max = lista_values[idx];
      if (lista_values[idx] < torque_min) torque_min = lista_values[idx];
      soma += lista_values[idx];
    }
    torque_med = soma / contador;
  } else {
    torque_max = 0;
    torque_min = 0;
    torque_med = 0;
  }
  return RES_COMPLETED;
}

// Retorna false se a sessao foi cancelada
bool normal(Sentido sentido) {
  contador = 0;
  last_pulses = encoder->getPulses();
  lcd_timer.reset();
  rpmTime.reset();

  while (!lcd_timer.isReady()) {
    if (telaLinkAbortRequested()) {
      return false;
    }

    unsigned long dt = rpmTime.getTimePassed();
    if (dt > (unsigned long)sample_t_register) {
      current_pulses = encoder->getPulses();
      delta_pulses = pulsosNoSentido(current_pulses - last_pulses, sentido);
      double revolutions = delta_pulses / pulses_per_rev;
      actual_rpm = revolutions * (60000.0 / dt);

      rpmTime.reset();
      last_pulses = current_pulses;
      Serial.print("; actual rpm: ");
      Serial.print(actual_rpm);
      Serial.print("; time: ");
      Serial.println(lcd_timer.getTimePassed());

      if (resetEncoderIfExceedsLimit()) continue;
      if (contador < MAX_SAMPLES) {
        lista_values[contador] = actual_rpm;
        tempo[contador] = lcd_timer.getTimePassed();
        contador++;
      }
    }
    lcd.setCursor(0, 1);
    lcd.print("Frequency: ");
    lcd.print(actual_rpm);
    printTime();
  }

  saved->push_normal(tempo, lista_values, contador);
  return true;
}

// Menu de espera no LCD (comando recebido ou reset de Wi-Fi)
void waitCommandOrConfig() {
  int page = 0;
  int lastDrawnPage = -1;
  bool prevBtn = btn->getPress();
  char lastLine0[17] = "";
  char lastLine1[17] = "";
  unsigned long lastRefresh = 0;

  lcd.clear();

  while (true) {
    // Conferir se o comando 'iniciar sessao' foi recebido
    if (telaLinkTakeStartCommand(&activeCmd)) {
      if (activeCmd.mode == CT_MODE_NORMAL) STATE = NORMAL;
      else if (activeCmd.mode == CT_MODE_PASSIVO) STATE = PASSIVE;
      else if (activeCmd.mode == CT_MODE_RESISTIVO) STATE = FADE;
      return;
    }

    // Troca de tela com o joystick
    if (joy->middle()) {
      joystick_check = true;
    } else if ((joy->left() || joy->right()) && joystick_check) {
      joystick_check = false;
      page = 1 - page;
    }

    // Reset do Wi-Fi ao clicar no joystick
    bool btnNow = btn->getPress();
    bool btnClicked = btnNow && !prevBtn;
    prevBtn = btnNow;
    if (btnClicked && page == 1) {
      lcd.clear();
      lcdPrintLine(0, "Resetando Wi-Fi");
      lcdPrintLine(1, "Reiniciando...");
      delay(500);
      resetWifi();
      delay(500);
      reset();
    }

    // Atualiza o LCD
    unsigned long now = millis();
    if (page != lastDrawnPage || now - lastRefresh >= 250) {
      lastRefresh = now;
      char line0[17];
      char line1[17];

      if (page == 0) {
        strlcpy(line0, "Ultimo comando:", sizeof(line0));
        telaLinkGetLastCommand(line1, sizeof(line1));
      } else {
        if (WiFi.status() == WL_CONNECTED) {
          String ssid = WiFi.SSID();
          strlcpy(line0, ssid.length() ? ssid.c_str() : "Wi-Fi conectado", sizeof(line0));
        } else {
          strlcpy(line0, "AP:CicloErgom.", sizeof(line0));
        }
        strlcpy(line1, "Clique: Resetar", sizeof(line1));
      }

      if (page != lastDrawnPage || strcmp(line0, lastLine0) != 0) {
        lcdPrintLine(0, line0);
        strlcpy(lastLine0, line0, sizeof(lastLine0));
      }
      if (page != lastDrawnPage || strcmp(line1, lastLine1) != 0) {
        lcdPrintLine(1, line1);
        strlcpy(lastLine1, line1, sizeof(lastLine1));
      }
      lastDrawnPage = page;
    }

    delay(25);
  }
}

//******MAIN******//

void setup() {
  Serial.begin(9600);
  inicializaComponentes();
  xTaskCreatePinnedToCore(
      TaskWifiCode,     // Task function.
      "TaskWifi",       // name of task.
      10000,            // Stack size of task
      NULL,             // parameter of the task
      1,                // priority of the task
      &TaskWifiHandle,  // Task handle
      0);               // pin task to core 0
  delay(500);

  STATE = STAND_BY;
}

void loop() {
  const Sentido sentido = activeCmd.direction == CT_DIRECTION_REVERSE
                            ? Sentido::Inverso : Sentido::Padrao;

  switch (STATE) {
    case STAND_BY:
      waitCommandOrConfig();
      return;

    case PASSIVE: {
      Serial.printf("Modo passivo: %u min, %u RPM\n",
                    (unsigned)activeCmd.duration_min, (unsigned)activeCmd.param);
      motorController->Set_L(0);
      goal_rpm = activeCmd.param;
      duration_register = (int)activeCmd.duration_min * 60000;
      sample_t_register = duration_register / 100;
      lcd_timer.setInterval(duration_register);
      lcd.clear();

      if (telaLinkAbortRequested()) {
        telaLinkConfirmAbort();
        resetSessionState();
        return;
      }
      telaLinkRespondStart(activeCmd.request_id, CT_START_OK);

      bool completed = passivo(sentido);
      motorController->Set_L(0);
      lcd.clear();
      if (!completed) {
        lcdPrintLine(0, "Sessao abortada");
        telaLinkConfirmAbort();
      } else {
        lcdPrintLine(0, "Enviando dados");
        telaLinkSendPending(saved);
        telaLinkFinishSession();
      }
      delay(200);
      resetSessionState();
      return;
    }

    case NORMAL: {
      Serial.printf("Modo normal: %u min\n", (unsigned)activeCmd.duration_min);
      motorController->Set_L(0);
      duration_register = (int)activeCmd.duration_min * 60000;
      sample_t_register = duration_register / 100;
      lcd_timer.setInterval(duration_register);
      lcd.clear();

      if (telaLinkAbortRequested()) {
        telaLinkConfirmAbort();
        resetSessionState();
        return;
      }
      telaLinkRespondStart(activeCmd.request_id, CT_START_OK);

      bool completed = normal(sentido);
      motorController->Set_L(0);
      lcd.clear();
      if (!completed) {
        lcdPrintLine(0, "Sessao abortada");
        telaLinkConfirmAbort();
      } else {
        lcdPrintLine(0, "Enviando dados");
        telaLinkSendPending(saved);
        telaLinkFinishSession();
      }
      delay(200);
      resetSessionState();
      return;
    }

    case FADE: { // caso resistivo
      Serial.printf("Modo resistivo: %u min, nivel %u\n",
                    (unsigned)activeCmd.duration_min, (unsigned)activeCmd.param);
      disableResistance();
      if (!RESISTIVE_TEST_ENABLED || activeCmd.param < 1 || activeCmd.param > RESISTIVE_LEVEL_COUNT) {
        telaLinkRespondStart(activeCmd.request_id, CT_START_INVALID);
        resetSessionState();
        return;
      }

      resistance_level = activeCmd.param - 1;
      duration_register = (int)activeCmd.duration_min * 60000;
      sample_t_register = duration_register / 100;
      lcd_timer.setInterval(duration_register);

      int res = resistivo(activeCmd.request_id, sentido);
      disableResistance();
      if (res == RES_CAL_FAILED) {
        resetSessionState();
        return;
      }

      lcd.clear();
      if (res == RES_ABORTED) {
        lcdPrintLine(0, "Sessao abortada");
        telaLinkConfirmAbort();
      } else {
        lcdPrintLine(0, "Enviando dados");
        telaLinkSendPending(saved);
        telaLinkFinishSession();
        lcdPrintLine(0, "FIM");
      }
      delay(200);
      resetSessionState();
      return;
    }

    default:
      STATE = STAND_BY;
      return;
  }
}
