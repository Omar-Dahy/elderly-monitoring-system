#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

// ===== Pins =====
#define BUTTON_PIN  27   // Active LOW
#define BUZZER_PIN  26   // Active HIGH

// ===== Screen settings =====
#define SCREEN_W 240
#define SCREEN_H 240
#define LINE_H 24
#define MAX_LINES (SCREEN_H / LINE_H)

// ===== States =====
bool lastBtnState = HIGH;
bool alarmState = false;

#define BUZZER_HIGH  LOW
#define BUZZER_LOW HIGH

void clearScreen() {
  tft.fillScreen(TFT_BLACK);
}

void drawLine(int line, String text) {
  if (line < 0 || line >= MAX_LINES) return;

  int y = line * LINE_H;

  tft.fillRect(0, y, SCREEN_W, LINE_H, TFT_BLACK);

  tft.setTextFont(4);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setCursor(0, y);

  tft.print(text);
}

void handleCommand(String cmd) {
  cmd.trim();

  // ===== CLEAR SCREEN =====
  if (cmd == "CLEAR") {
    clearScreen();
    return;
  }

  // ===== BUZZER ON =====
  if (cmd == "BUZZER_ON") {
    alarmState = false;
    digitalWrite(BUZZER_PIN, BUZZER_HIGH);
    return;
  }

  // ===== BUZZER OFF =====
  if (cmd == "BUZZER_OFF") {
    alarmState = false;
    digitalWrite(BUZZER_PIN, BUZZER_LOW);
    return;
  }

  // ===== ALARM TOGGLE =====
  if (cmd == "ALARM_TOGGLE") {
    alarmState = !alarmState;
    return;
  }

  // ===== LINE:TEXT =====
  int sep = cmd.indexOf(':');
  if (sep == -1) return;

  int line = cmd.substring(0, sep).toInt();
  String text = cmd.substring(sep + 1);

  drawLine(line, text);
}

void setup() {
  Serial.begin(115200);

  pinMode(BUTTON_PIN, INPUT_PULLUP);   // Active LOW
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, HIGH);

  tft.init();
  tft.setRotation(0);
  clearScreen();

  tft.setTextFont(4);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setCursor(1, 100);
  tft.print("Booting......");

  tft.setCursor(1, 125);
  tft.print("Waiting for Raspberry pi....");
}

void loop() {

  // ===== Serial input =====
  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    handleCommand(cmd);
  }

  // ===== Button (ACTIVE LOW) =====
  bool btn = digitalRead(BUTTON_PIN);

  if (btn != lastBtnState) {
    lastBtnState = btn;

    if (btn == LOW) Serial.println("BTN:0");  // pressed
    else Serial.println("BTN:1");             // released
  }

  // ===== Alarm mode =====
  if (alarmState) {
    digitalWrite(BUZZER_PIN, BUZZER_HIGH);
    delay(120);
    digitalWrite(BUZZER_PIN, BUZZER_LOW);
    delay(120);
  }
}
