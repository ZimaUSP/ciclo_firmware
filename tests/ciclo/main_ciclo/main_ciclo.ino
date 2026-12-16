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

#include <WiFiClient.h>
#include <WebServer.h>
#include <ESPmDNS.h>

#include <WiFiManager.h> 

#include <ArduinoJson.h>

#include "soc/sens_reg.h" // needed for manipulating ADC2 control register
#include "CSV.hpp"
#include "Memory.hpp"
#include "Website.hpp"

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
CSV *csv;
Memory* saved;
WEBSITE* web;
current_sensor *cur;

//******GLOBAL VARIABELS******//
//Numero de sessoes website/memoria
// #define MAX_SAMPLES 5
// #define N_SESSIONS 8

// Time
unsigned long current_t;
unsigned long last_t;
unsigned long delta_t;
unsigned long previous_time = 0; // passivo
unsigned long previous_time_register = 0;
//int t_Duration;
//char t[2];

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
//int verif;
double output;
char STATE = MODE;
double revolutions;
bool joystick_check;

//resistivo
double t0, torque, torque_max, torque_min, torque_med;
float acs;
char t[10];  // Aumentado o tamanho do buffer de sprintf
int offset, pot, sum, i, contador,pwm_motor;
int resistance_level;
double  t_Duration = 0.5;
int verif = 1;
int n_sessions;
double lista_values [MAX_SAMPLES];
int tempo [MAX_SAMPLES];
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


//Parametros para joystick
uint32_t adc_register;
uint32_t wifi_register;

//Parametros para website
WebServer server(80);  
WiFiManager wm; //objeto da classe wifimanager
const char* MDNSDOMAIN = "ciclo";

//******FUNCTIONS******//

void setEndpoints() {

  server.on("/", [](){
    server.sendHeader("Location", "/resistivo/sessions", true);
    server.send(301, "text/plain", "");
  });
  
  server.on("/chart", [](){
    String Websitehtml = web->websiteChart();
    server.send(200,"text/html", Websitehtml);
  });

  server.on("/resistivo/sessions", [](){
    String Websitehtml = web->websiteResistivo();
    server.send(200,"text/html", Websitehtml);
  });

  server.on("/normal/sessions", [](){
    String Websitehtml = web->websiteNormal();
    server.send(200,"text/html", Websitehtml);
  });

  server.on("/passivo/sessions", [](){
    String Websitehtml = web->websitePassivo();
    server.send(200,"text/html", Websitehtml);
  });

  server.on("/graficos", [](){
    String Websitehtml = web->websiteGRAFICOS();
    server.send(200,"text/html", Websitehtml);
  });

  server.on("/data/resistivo/sessions", getData); //pega dados resistivo
  server.on("/data/passivo/sessions", getData); //pega dados passivo
  server.on("/data/normal/sessions", getData); //pega dados normal

  server.on("/number/resistivo/sessions", numberSessions); //pega o número de sessões 
  server.on("/number/passivo/sessions", numberSessions); //pega o número de sessões 
  server.on("/number/normal/sessions", numberSessions); //pega o número de sessões 

  server.on("/data/resistivo/sessions/csv", getCSV);
  server.on("/data/passivo/sessions/csv", getCSV);
  server.on("/data/normal/sessions/csv", getCSV);
}

void getCSV() {
  String path = server.uri(); //pega a path

  String string_id = server.arg("id"); //pega id da session em string

  Serial.print("URL: ");
  Serial.println(string_id);

  int id = string_id.toInt(); //transforma o id string para int 

  int size = 0;
  double* dados_torque = NULL;
  int* dados_tempo = NULL;
  CSV *csv = new CSV();
  String data = "";
  if(path == "/data/resistivo/sessions/csv"){ // requisição dos dados do modo resistivo
    size = saved->size_resistivo(id);
    dados_torque = (double*)calloc(size, sizeof(double));
    dados_tempo =  (int*)calloc(size, sizeof(int));
    saved->get_resistivo(id, dados_tempo, dados_torque);
    data = csv->to_csv("Torque", dados_torque, "Tempo", dados_tempo, size);
  }
  else if(path == "/data/passivo/sessions/csv"){ // requisição dos dados do modo passivo
    size = saved->size_passivo(id);
    dados_torque = (double*)calloc(size, sizeof(double));
    dados_tempo =  (int*)calloc(size, sizeof(int));
    saved->get_passivo(id, dados_tempo, dados_torque);
    data = csv->to_csv("Frequência", dados_torque, "Tempo", dados_tempo, size);
  }
  else if(path == "/data/normal/sessions/csv"){ // requisição dos dados do modo normal
    size = saved->size_normal(id);
    dados_torque = (double*)calloc(size, sizeof(double));
    dados_tempo =  (int*)calloc(size, sizeof(int));
    saved->get_normal(id, dados_tempo, dados_torque);
    data = csv->to_csv("Frequência", dados_torque, "Tempo", dados_tempo, size);
  }
  server.send(200, "text/csv", data);
  free(dados_torque);
  free(dados_tempo);
  }

void getData() {
  // send response to request
  // server.send(int STATUS, string CONTENT-TYPE, string DATA_TO_SEND);

  String path = server.uri(); //pega a path

  String string_id = server.arg("id"); //pega id da session em string

  Serial.print("URL: ");
  Serial.println(string_id);

  int id = string_id.toInt(); //transforma o id string para int 

  int size = 0;
  double *dados_torque = NULL;
  int *dados_tempo =  NULL;

  if(path == "/data/resistivo/sessions"){ // requisição dos dados do modo resistivo
    size = saved->size_resistivo(id);
    dados_torque = (double*)calloc(size, sizeof(double));
    dados_tempo =  (int*)calloc(size, sizeof(int));
    saved->get_resistivo(id, dados_tempo, dados_torque);
  }
  else if(path == "/data/passivo/sessions"){ // requisição dos dados do modo passivo
    size = saved->size_passivo(id);
    dados_torque = (double*)calloc(size, sizeof(double));
    dados_tempo =  (int*)calloc(size, sizeof(int));
    saved->get_passivo(id, dados_tempo, dados_torque);
  }
  else if(path == "/data/normal/sessions"){ // requisição dos dados do modo normal
    size = saved->size_normal(id);
    dados_torque = (double*)calloc(size, sizeof(double));
    dados_tempo =  (int*)calloc(size, sizeof(int));
    saved->get_normal(id, dados_tempo, dados_torque);
  }

  JsonDocument doc; //cria objeto json

  JsonArray tempo = doc["tempo"].to<JsonArray>(); //cria o objeto tempo no documento json

  for(int i=0; i<size; i++){
    tempo.add(dados_tempo[i]); //add os valores colhidos para o objeto tempo
  }

  JsonArray torque = doc["torque"].to<JsonArray>(); //cria o objeto torque no documento json

  for(int i=0; i<size; i++){
    torque.add(dados_torque[i]); //add os valores colhidos para o objeto torque
  }

  String output;

  doc.shrinkToFit();  // optional

  serializeJson(doc, output); //serializa o objeto (formata ele para string)

  server.send(200, "text/json", output); //envia output em formato json
  free(dados_torque);
  free(dados_tempo);
}

void numberSessions(){

  int n_sessions;

  String path = server.uri(); //pega a path

  if(path == "/number/resistivo/sessions"){ // requisição dos dados do modo resistivo
    n_sessions = saved->get_saved_sessions_resistivo();
  }

  else if(path == "/number/passivo/sessions"){ // requisição dos dados do modo passivo
    n_sessions = saved->get_saved_sessions_passivo();
  }
  else if(path == "/number/normal/sessions"){ // requisição dos dados do modo normal
    n_sessions = saved->get_saved_sessions_normal();
  }
  //n_sessions = saved->get_saved_sessions_resistivo();
  JsonDocument doc; // cria o documento em formato json 

  JsonArray sessions = doc["sessions"].to<JsonArray>(); // cria o objeto sessions
  sessions.add(n_sessions); // adiciona valor de sessions para o objeto json sessions

  String output; // cria uma string chamada output

  doc.shrinkToFit();  // optional

  serializeJson(doc, output); //serializa o objeto (formata ele para string)
  server.send(200, "text/json", output);
}

void handleNotFound() {
  String message = "File Not Found\n\n";
  message += "URI: ";
  message += server.uri();
  message += "\nMethod: ";
  message += (server.method() == HTTP_GET) ? "GET" : "POST";
  message += "\nArguments: ";
  message += server.args();
  message += "\n";
  for (uint8_t i = 0; i < server.args(); i++) {
    message += " " + server.argName(i) + ": " + server.arg(i) + "\n";
  }
  server.send(404, "text/plain", message);
}

void conectarWiFi() {
    Serial.println("Conectando ao Wi-Fi...");
    WiFi.mode(WIFI_STA);
    bool res = wm.autoConnect("CicloErgometro"); 
    
    if(!res) { 
        Serial.println("Falha ao conectar"); 
        ESP.restart(); //reseta o esp caso nao tenha sido possivel conectar
    }
    else {  
      Serial.println("Conectado!"); //verifica se foi possivel conectar ao wifi
    } 

    Serial.println("");
    Serial.print("Rede: ");
    Serial.println(WiFi.SSID());
    Serial.print("Endereco de IP: ");
    Serial.println(WiFi.localIP());

    server.on("/inline", []() {
      server.send(200, "text/plain", "this works as well");
    });

    setEndpoints();

    if (!MDNS.begin(MDNSDOMAIN)) {
        Serial.println("Error setting up MDNS responder!");
        while(1) {
            delay(1000);
        }
    }
    Serial.println("mDNS responder started");

    server.begin();

    // Add service to MDNS-SD
    MDNS.addService("http", "tcp", 80);
}

void resetWifi() { //reseta as informacoes de wifi salvas
  Serial.println("Resetando o wifi");
  wm.resetSettings();
}

void TaskWifiCode( void * pvParameters ){
  Serial.print("TaskWifi running on core ");
  Serial.println(xPortGetCoreID());

  conectarWiFi();

  while (true) {
    server.handleClient();
    delay(2);//allow the cpu to switch to other tasks
  }
}

void inicializaComponentes() {
  // Inicialização dos objetos
  encoder = new Encoder(a_pin, b_pin, 0, Nominal_pulses, Mode);
  encoder->init();

  motorController = new H_bridge_controller(r_pin, l_pin, PWM_frequency_channel, PWM_resolution_channel, R_channel, L_channel);
  motorController->init();

  PID_vel = new PID(kp, ki, kd, wind_up_saturation);
  PID_resistance = new PID(resistive_kp, resistive_ki, 0, resistive_integral_limit, -resistive_pid_adjustment_limit, resistive_pid_adjustment_limit);


  // Inicialização das variáveis
  last_t = millis();
  last_pulses = encoder->getPulses();

  btn = new Button(btn_pin, 2);
  btn->init();

  lcd.init();  // initialize the lcd
  //lcd.noBacklight();
  last_t = millis();

  joy = new Joystick(pot_pin, adc_register, wifi_register);
  cur = new current_sensor(acs_pin, 18, 20);
  cur->init();
  csv = new CSV();
  web = new WEBSITE();
  saved = new Memory();
    
}

// Get frequecy of pot (incluir na classe do potenciometro)
int mapPotValueToRPM(int potValue) {
  return map(potValue, 0, 4095, 0, 50);  // rpm
}

// Control to evit Overflow
bool resetEncoderIfExceedsLimit() {
  if (current_pulses > MAX_ENCODER_VALUE || current_pulses < -MAX_ENCODER_VALUE) {
    Serial.println("\n encoder pulses reset");
    encoder->setPulses(0);
    last_pulses = 0;
    return true;
  }
  return false;
}

// PID control
void controlMotorSpeedWithPID() {
  output = PID_vel->computePID(actual_rpm, goal_rpm, 0.5); //, error, integrative_term, d_error);
  //Serial.print("; output: ");
  //Serial.print(output);
  //PID_vel->imprimir();
  // Não há diferença de tempo entre o momento que o PID é chamado e o momento
  // que o output é calculado, e o momento que o output é aplicado no motor.
  //Serial.print("; Tempo PID: ");
  //Serial.println(lcd_timer.getTimePassed());
  
  if (output < 0) {
    output = max(output, -(double)passive_pid_output_limit);
    motorController->Set_R(-output);
  } else {
    output = min(output, (double)passive_pid_output_limit);
    motorController->Set_L(output);
  }
  //Serial.println("---------------------------------------------------------------------------------------");
}

// Turns it off and on to reset the program

void reset() {
  ESP.restart();
}
// Implemetation passive Mode (Criar Classe passivo para implementar esses controle e evitar de ter muita coisa na main)
void passivo() {
  contador = 0;
  previous_time = 0;
  previous_time_register = 0;
  Espasmo = false;

  lcd_timer.reset();
  rpmTime.reset();
  PID_vel->reset();
  
  // Resetar o array de torques
  for (int i = 0; i < MAX_SAMPLES; i++) {
      lista_values[i] = 3.0;
      tempo[i]=3;
  }

  motorController->Set_L(0);
  delay(200);

  float current_zero = 0;
  for (int k = 0; k < 16; k++) {
    current_zero += cur->get_current();
    delay(10);
  }
  current_zero /= 16; // corrente de repouso lida (media) (ref)

  float current_baseline = 0;     // corrente típica aprendida durante a sessão
  bool baseline_ready = false; // ja recebeu algum valor 
  unsigned long suspect_since = 0; // 0 = nenhuma condição suspeita em curso
  unsigned long session_start = millis();

  lcd_timer.reset();
  rpmTime.reset();
  PID_vel->reset();

  while (!lcd_timer.isReady()) {
    // Usar dt para calcular a passagem de tempo ao invés de usar um timer separado
    // que precisa chamar uma outra função diminui a latência no cálculo do próprio tempo
    double dt = rpmTime.getTimePassed() - previous_time;
    double dt_register = rpmTime.getTimePassed() - previous_time_register;
    if (dt > sample_t) {      
      //Serial.print("; dt: ");
      //Serial.print(dt);
      current_pulses = encoder->getPulses();
      delta_pulses = current_pulses - last_pulses;
      double revolutions = delta_pulses/pulses_per_rev;
      actual_rpm = revolutions*(60000/dt); // Ao invés de dividir por sample_t, deve ser dividido pelo tempo que um loop demora
      //Serial.print("; Rpm: ");
      //Serial.print(actual_rpm);

      previous_time = rpmTime.getTimePassed(); //rpmTime.reset();

      int sample_t_register = duration_register/100;
      if(dt_register > sample_t_register){
        if(contador <= MAX_SAMPLES) {
          lista_values[contador] = actual_rpm;
          tempo[contador]=contador*sample_t;
          contador++;
        }
        previous_time_register = rpmTime.getTimePassed();
      }

      last_pulses = current_pulses;

      controlMotorSpeedWithPID();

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
          break;  //encerra a sessão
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
    Serial.println("ESPASMO DETECTADO - sessao interrompida");
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Espasmo!       ");
    lcd.setCursor(0, 1);
    lcd.print("Sessao parada  ");
  }

  saved->push_passivo(tempo, lista_values, contador);  // era contador + 1

  if (Espasmo) {
    while (!btn->getPress()) {  // espera o botão antes do reset
      delay(10);
    }
  }
}


//Implementation resistivo mode
void disableResistance() {
    motorController->Set_R(0);
    PID_resistance->reset();
    pwm_motor = 0;
}

void executarLogicaResistivo() {

    //if (done)
    //  return;'
    Serial.println("executar lógica");
    //website_data();
    resistance_level = selectResistanceLevel();

    delay(500);
    duration_register = duration() * 60000;
    sample_t_register = duration_register/100;
    lcd_timer.setInterval(duration_register);
    delay(500);
    lcd.clear();


    if (verificationResistivo() < 1) {
        disableResistance();
        delay(500);
        return;
    }


    resistivo();
    print_torque_results();
    delay(500);
    Serial.println("logica executada");
}

int selectResistanceLevel() {
    int level = 0;
    lcd.setCursor(0, 0);
    lcd.print("              ");
    
    while (!btn->getPress()) {
        //Serial.println("Botão não apertado");
        if (joy->middle()) {
            // Serial.println("Middle");
            joystick_check = true;
        }
        if (joy->left() && joystick_check) {
            if (level > 0) {
                level--;
                joystick_check = false;
            }
        } else if (joy->right()  && joystick_check) {
            if (level < RESISTIVE_LEVEL_COUNT - 1) {
                level++;
                joystick_check = false;
            }
        }
        lcd.setCursor(0, 0);
        lcd.print("Nivel resistivo ");
        lcd.setCursor(0, 1);
        lcd.print("Nivel: ");
        lcd.print(level + 1);
        lcd.print("       ");
        delay(10);  // Evitar sobrecarga do loop
    }
    return level;
}

void resistivo() {
    delay(200);
    contador = 0;
    // Resetar o array de torques
    for (int i = 0; i < MAX_SAMPLES; i++) {
        lista_values[i] = 3.0;
        tempo[i]=3;
    }
    disableResistance();

    const float target_torque = RESISTIVE_TORQUE_LEVELS[resistance_level];
    const int base_pwm = RESISTIVE_BASE_PWM[resistance_level];
    // Allow feedback to cancel all feed-forward, retaining the tested upper correction.
    PID_resistance->setOutputLimits(-base_pwm, min(resistive_pid_adjustment_limit, resistive_pwm_limit - base_pwm));
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Calibrando zero");
    delay(500);

    float current_zero = 0;
    float minimum_current = acs_max_amp;
    float maximum_current = -acs_max_amp;
    const int calibration_pulses = encoder->getPulses();
    bool zero_valid = true;
    for (int i = 0; i < 16; i++) {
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
      lcd.print("Falha zero");
      Serial.println("Resistivo: zero calibration failed; keep mechanism stationary and retry.");
      delay(2000);
      return;
    }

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

    while (!lcd_timer.isReady() ) {
      unsigned long now = millis();

      if (now - last_control_time >= resistive_control_interval) {
        last_control_time = now;

        double pulses = encoder->getPulses();
        pulse_change = pulses - previous_resistive_pulses;
        previous_resistive_pulses = pulses;
        bool reverse_motion = pulse_change * resistive_forward_sign < 0;

        if (pulse_change * resistive_forward_sign > 0) {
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
          motorController->Set_R(pwm_motor);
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
    delay(500);
    if (contador > 0) {  // Evitar divisão por zero
        torque_max = lista_values[0];
        torque_min = lista_values[0];
        double soma = 0.0;

        for (int i = 0; i < contador; i++) {
            if (lista_values[i] > torque_max) {
                torque_max = lista_values[i];
            }
            if (lista_values[i] < torque_min) {
                torque_min = lista_values[i];
            }
            soma += lista_values[i];
        }
        // Calcular a média
        torque_med = soma / contador;
    } else {
        torque_max = 0;
        torque_min = 0;
        torque_med = 0;
    }
    delay(100);
}

void print_torque_results() {
    lcd.clear();
    delay(10);
    lcd.setCursor(0, 0);
    lcd.print("Max:");
    sprintf(t, "%.2f", torque_max);  // Exibe com 2 casas decimais
    lcd.print(t);
    lcd.print("Min:");
    sprintf(t, "%.2f", torque_min);
    lcd.print(t);
    lcd.setCursor(0, 1);
    lcd.print("Med:");
    sprintf(t, "%.2f", torque_med);
    lcd.print(t);
    lcd.clear();
    delay(10);
    lcd.setCursor(0, 0);
    lcd.print("Fim");
    delay(1000);
    lcd.clear();
}

// Implemetation normal Mode (Criar Classe normal para implementar esses controle e evitar de ter muita coisa na main)

void normal() {
  contador = 0;
  lcd_timer.reset();
  rpmTime.reset();
  //website_data();
  while (!lcd_timer.isReady()) {  //tempo nao acaba

    if (rpmTime.getTimePassed() > sample_t_register) {
      current_pulses = encoder->getPulses();
      Serial.print("; current_pulses: ");
      Serial.print(current_pulses);
      delta_pulses = current_pulses - last_pulses;
      Serial.print("; delta_pulses: ");
      Serial.print(delta_pulses);
      double revolutions = delta_pulses/pulses_per_rev;
      actual_rpm = revolutions*(60000/400);
      
      rpmTime.reset();
      last_pulses = current_pulses;
      Serial.print("; actual rpm: ");
      Serial.print(actual_rpm);
      Serial.print("; time: ");
      Serial.println(lcd_timer.getTimePassed());

      if(resetEncoderIfExceedsLimit()) continue;
      if(contador < MAX_SAMPLES) {

        lista_values[contador] = actual_rpm;
        tempo[contador]=contador*sample_t;
        contador++;
      }

    }
    lcd.setCursor(0, 1);
    lcd.print("Frequency: ");
    lcd.print(actual_rpm);
    printTime();
  }
  saved->push_normal(tempo, lista_values, contador + 1);
}

void setMode() {
  double pageSelect = 0;
  lcd.clear();
  lcd.print("Escolha o modo ");
  while (!btn->getPress()){
    if (joy->middle()) {
      joystick_check=true;
    } else if (joy->left() && joystick_check) {
      joystick_check = false;
      if(pageSelect > 0 ){
        pageSelect--;
      } else {
        pageSelect = 3;
      }
    } else if (joy->right() && joystick_check) {
      joystick_check = false;
      if(pageSelect < 3) {
          pageSelect++;
      } else {
        pageSelect = 0;
      }
    }
    if (pageSelect ==0 ) {
      STATE = NORMAL;
      lcd.setCursor(0, 1);
      lcd.print("Modo Normal   ");
    } else if (pageSelect == 1) {
      STATE = PASSIVE;
      lcd.setCursor(0, 1);
      lcd.print("Modo Passivo   ");
    } else if (pageSelect == 2) {
      STATE = FADE;
      lcd.setCursor(0, 1);
      lcd.print("Modo Resistivo   ");
    } else if (pageSelect == 3) {
      STATE = CONFIG;
      lcd.setCursor(0, 1);
      lcd.print("Configuracoes ");
    }
  }
}

// Print in LCD the MODE select
void printSelectedMode() {
  lcd.clear();
  lcd.setCursor(0, 0);
  switch (STATE) {
    case NORMAL:
      lcd.print("Selecionado:  ");
      lcd.setCursor(0, 1);
      lcd.print("Modo Normal   ");
      lcd.setCursor(0, 1);
      return;

    case PASSIVE:
      lcd.print("Selecionado:  ");
      lcd.setCursor(0, 1);
      lcd.print("Modo Passivo  ");
      lcd.setCursor(0, 1);
      return;

    case FADE:
      lcd.print("Selecionado:  ");
      lcd.setCursor(0, 1);
      lcd.print("Modo Resistivo     ");
      lcd.setCursor(0, 1);
      return;

    case CONFIG:
      lcd.print("Selecionado:  ");
      lcd.setCursor(0, 1);
      lcd.print("Configuracoes     ");
      lcd.setCursor(0, 1);
      return;
  }
}

//Selection of the configuration options
void selectConfig() {
  double pageSelect = 0;
  lcd.clear();
  lcd.print("Configuracoes:");
    while (!btn->getPress()){
    if (joy->middle()) {
      joystick_check=true;
    } else if (joy->left() && joystick_check) {
      joystick_check = false;
      if(pageSelect > 0 ){
        pageSelect--;
      } else {
        pageSelect = 2;
      }
    } else if (joy->right() && joystick_check) {
      joystick_check = false;
      if(pageSelect < 2) {
          pageSelect++;
      } else {
        pageSelect = 0;
      }
    }

    if (pageSelect ==0 ) {
      STATE = GETIP;
      lcd.setCursor(0, 1);
      lcd.print("Obter o IP    ");
    } else if (pageSelect == 1) {
      STATE = RESETWIFI;
      lcd.setCursor(0, 1);
      lcd.print("Resetar o Wifi");
    } else if (pageSelect == 2) {
      STATE = BACK;
      lcd.setCursor(0, 1);
      lcd.print("Voltar        ");
  }
  }
}

//Implementation of the configuration tab
void configMode() {
  lcd.clear();
  lcd.setCursor(0, 0); 
  switch (STATE) {
    case GETIP:
      lcd.setCursor(0,0);
      lcd.print("IP:");
      lcd.setCursor(0,1);
      lcd.print(WiFi.localIP());
      delay(2000);
      return;
    
    case RESETWIFI:
      lcd.setCursor(0,0);
      lcd.print("Resetando o wifi...");
      delay(500);
      resetWifi();
      return;

    case BACK: //volta (reseta o esp)
      reset();
      return;
}
}

// Select Duration
int duration() {
  int t_Duration = 1;
  lcd.setCursor(0, 0);
  lcd.print("              ");
  while (!btn->getPress()){
         if (joy->middle())
            {
                joystick_check=true;
            }
            if (joy->left() && joystick_check)
            {
                if(t_Duration > 1){
                    t_Duration--;
                    joystick_check = false;
                }
            }
            //else if (analogRead(pot_pin) == 4095 && joystick_check)
            else if (joy->right() && joystick_check)
            {
                if(t_Duration != 10){
                    t_Duration++;
                    joystick_check = false;
                }
            }   
    lcd.setCursor(0, 0);  // MAX(15,1) linha, coluna
    lcd.print("Duration: ");
    sprintf(t, "%02d", t_Duration);
    lcd.print(t);
    lcd.print(":00  ");
  }
  return t_Duration;
}

// Print stopwatch in LCD

void printTime() {
  lcd.setCursor(0, 0);
  lcd.print("Duration: ");
  sprintf(t, "%02d", lcd_timer.getMinutes());
  lcd.print(t);
  lcd.print(":");
  sprintf(t, "%02d", lcd_timer.getSeconds());
  lcd.print(t);
}

void printFrequency() {
  lcd.setCursor(0, 0);
  lcd.print("Frequency: ");
  sprintf(t, "%02d", goal_rpm);
  lcd.print(t);
}


// Get frequency (Implementar como Vetor quando criar a Classe)
int goalRPM() {
  while (!btn->getPress()){
    if (!joy->right() && !joy->left())
    {
      joystick_check=true;
    }
    if (joy->left() && joystick_check)
    {
      if(goal_rpm >= 15){
        goal_rpm -= 5;
        joystick_check = false;
      }
    }
    else if (joy->right() && joystick_check)
    {
      if(goal_rpm <= 80){
        goal_rpm += 5;
        joystick_check = false;
      }
    }   
    printFrequency();
  }
  return goal_rpm;
}


// Verification

int verificationResistivo() {
  lcd.clear();

  if (!RESISTIVE_TEST_ENABLED) {
    lcd.setCursor(0, 0);
    lcd.print("Niveis torque");
    lcd.setCursor(0, 1);
    lcd.print("Teste desativado");
    while (!btn->getPress()) {
      delay(10);
    }
    lcd.clear();
    return 0;
  }

  while (!btn->getPress()) {
    if (joy->left()) {
      verif = 0;
    }
    if (joy->right()) {
      verif = 1;
    }
    lcd.setCursor(0, 0);
    lcd.print("Nivel:");
    lcd.print(resistance_level + 1);
    lcd.print("|");
    lcd.print("Time:");
    sprintf(t, "%02d", lcd_timer.getInterval() / 60000);
    lcd.print(t);
    lcd.setCursor(0, 1);
    if (verif == 0) {
      lcd.print("Nao            ");
      lcd.setCursor(0, 1);
      lcd.noBacklight();
    }
    if (verif == 1) {
      lcd.print("Sim            ");
      lcd.setCursor(0, 1);
      lcd.noBacklight();
    }
  }
  lcd.clear();
  return verif;
}

int verificationPassivo() {
  lcd.clear();
  while (!btn->getPress()) {
    if (joy->left())
    {
      verif = 0;
    }
    if (joy->right())
    {
      verif = 1;
    }
    lcd.setCursor(0, 0);
    lcd.print("Freq: ");
    sprintf(t, "%02d", goal_rpm);
    lcd.print(t);
    lcd.print("|");
    lcd.print("Time:");
    sprintf(t, "%02d", lcd_timer.getInterval() / 60000);
    lcd.print(t);
    lcd.setCursor(0, 1);
    if (verif == 0) {
      lcd.print("Nao            ");
      lcd.setCursor(0, 1);
      lcd.noBacklight();
    }
    if (verif == 1) {
      lcd.print("Sim            ");
      lcd.setCursor(0, 1);
      lcd.noBacklight();
    }
  }
  lcd.clear();
  return verif;
}


//******MAIN******//

void setup() {
  Serial.begin(9600);
  inicializaComponentes();
  xTaskCreatePinnedToCore(
                      TaskWifiCode,   // Task function.
                      "TaskWIfi",     // name of task.
                      10000,       // Stack size of task
                      NULL,        // parameter of the task
                      1,           // priority of the task
                      &TaskWifiHandle,      // Task handle to keep track of created task
                      0);          // pin task to core 0
  delay(500); 

  STATE = STAND_BY;
}

void loop() {

  switch (STATE) {
    case PASSIVE:
      //website_data();
      Serial.println("modo passivo");
      goal_rpm = goalRPM();
      delay(500);
      duration_register = duration() * 60000;
      sample_t_register = duration_register/100;
      lcd_timer.setInterval(duration_register);
      delay(500);
      lcd.clear();
      verif = verificationPassivo();
      delay(500);
      if (verif >= 1) {
        delay(500);
      }
      if (verif < 1) {
        STATE = STAND_BY;
        delay(500);
        return;
      }
      passivo();
      motorController->Set_L(0);
      // STATE = STAND_BY;
      lcd.clear();
      reset();
      return;

    case STAND_BY:
      setMode();
      printSelectedMode();
      delay(500);
      return;

    case NORMAL:
      delay(100);
      motorController->Set_L(0);
      duration_register = duration() * 60000;
      sample_t_register = duration_register/100;
      lcd_timer.setInterval(duration_register);
      delay(500);
      lcd.clear();

      normal();

      delay(500);
      reset();
      return;

    case FADE: //caso resistivo
      delay(100);
      motorController->Set_R(0);
      executarLogicaResistivo();
      delay(2);
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("FIM");
      delay(500);
      reset();
      return;

    case CONFIG:
      lcd.clear();
      selectConfig();
      configMode();
      delay(500);
      reset();
      return;
  }
}
