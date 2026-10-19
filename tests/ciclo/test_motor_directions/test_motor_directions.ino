#include "H_bridge_controller.hpp"
#include "config.hpp"

H_bridge_controller motor(r_pin, l_pin, PWM_frequency_channel, PWM_resolution_channel, R_channel, L_channel);

const int TEST_PWM = 40;
const int TEST_PWM_MAX = 60;
const unsigned long TEST_DURATION_MS = 2000;

void stopMotor() {
  motor.Set_R(0);
}

void runDirection(char direction) {
  int pwm = min(TEST_PWM, TEST_PWM_MAX);

  Serial.print("Testing channel ");
  Serial.print(direction);
  Serial.print(" at PWM ");
  Serial.print(pwm);
  Serial.print(" for ");
  Serial.print(TEST_DURATION_MS);
  Serial.println(" ms");

  if (direction == 'L') {
    motor.Set_L(pwm);
  } else {
    motor.Set_R(pwm);
  }

  unsigned long started_at = millis();
  while (millis() - started_at < TEST_DURATION_MS) {
    if (Serial.available() && toupper(Serial.read()) == 'O') {
      Serial.println("OFF received");
      break;
    }
    delay(1);
  }

  stopMotor();
  Serial.println("Motor OFF");
}

void setup() {
  Serial.begin(9600);
  motor.init();
  stopMotor();

  Serial.println();
  Serial.println("Motor direction diagnostic");
  Serial.println("Disconnect the patient before testing.");
  Serial.print("Send L to test Set_L(");
  Serial.print(TEST_PWM);
  Serial.println(") for 2 seconds.");
  Serial.print("Send R to test Set_R(");
  Serial.print(TEST_PWM);
  Serial.println(") for 2 seconds.");
  Serial.println("Send O to stop early.");
}

void loop() {
  if (!Serial.available()) {
    return;
  }

  char command = toupper(Serial.read());
  if (command == 'L' || command == 'R') {
    runDirection(command);
  } else if (command == 'O') {
    stopMotor();
    Serial.println("Motor OFF");
  }
}
