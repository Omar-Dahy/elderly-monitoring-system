#include <WiFi.h>
#include <WebServer.h>
#include <EEPROM.h>
#include <TFT_eSPI.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "webPage.h"

// =======================================================
// ================= PINS & CONSTANTS ====================
// =======================================================

#define BUTTON_PIN        32
#define BUZZER_PIN        19
#define BUZZER_ON         LOW
#define BUZZER_OFF        HIGH

#define TOTAL_LINES       7
#define LINE_HEIGHT       40
#define FONT_USED         4

#define EEPROM_SIZE       150
#define WIFI_FLAG_ADDR    0
#define SSID_ADDR         1
#define PASS_ADDR         65

#define WIFI_CONNECT_TIMEOUT_MS   15000
#define WIFI_RETRY_INTERVAL_MS    30000
#define SERIAL_STATUS_INTERVAL_MS 5000
#define WIFI_CHECK_INTERVAL_MS    5000

#define RPI_STATUS_CHECK_INTERVAL_MS  10000
#define RPI_NOTIFY_RETRY_INTERVAL_MS  15000

// =======================================================
// ================= FIRESTORE ===========================
// =======================================================

#define FIRESTORE_URL "https://firestore.googleapis.com/v1/projects/YOUR_PROJECT_ID/databases/(default)/documents/caregivers"

// ✅ كان 5000ms (كل 5 ثواني) — زودناه لـ 60 ثانية عشان متحملش الكونكشن
#define FIRESTORE_FETCH_MS   60000
#define MAX_PHONE_NUMBERS    20

String phoneNumbers[MAX_PHONE_NUMBERS];
int    phoneCount = 0;

unsigned long lastFirestoreFetch = 0;

// =======================================================
// ================= WIFI STATE MACHINE ==================
// =======================================================

enum class WiFiState {
  IDLE,
  CONNECTING,
  CONNECTED,
  FAILED,
  AP_ONLY
};

WiFiState wifiState = WiFiState::IDLE;

unsigned long wifiConnectStartTime = 0;
unsigned long lastWifiRetry        = 0;
unsigned long lastSerialStatus     = 0;
unsigned long lastWifiCheck        = 0;

String pendingSSID = "";
String pendingPass = "";
bool   connectRequested = false;

// ======================================================
// ================= RASPBERRY PI STATUS ================
// ======================================================

bool   rpiConnected        = false;
unsigned long lastRpiCheck = 0;
unsigned long lastRpiNotify = 0;
bool   rpiNotifyPending    = false;

// ✅ متغير جديد: نتابع لو الـ WiFi اتقطع عشان نبعت للـ Pi
bool wifiWasConnected = false;

// =======================================================
// ================= GLOBALS =============================
// =======================================================

TFT_eSPI  tft = TFT_eSPI();
WebServer server(80);

volatile bool buttonPressed = false;
bool alarmState = false;

const char* AP_SSID = "Ayn";
const char* AP_PASS = "REPLACE_WITH_AP_PASSWORD";

// =======================================================
// ================= ISR =================================
// =======================================================

void IRAM_ATTR handleButtonInterrupt() {
  buttonPressed = true;
}

// =======================================================
// ================= SCREEN ==============================
// =======================================================

void screenInit() {
  tft.init();
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);
  tft.setTextFont(FONT_USED);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

int getLineY(uint8_t line) {
  return line * LINE_HEIGHT;
}

void screenPrint(uint8_t line, const String& text) {
  if (line >= TOTAL_LINES) return;
  int y = getLineY(line);
  tft.fillRect(0, y, tft.width(), LINE_HEIGHT, TFT_BLACK);
  tft.setCursor(0, y);
  tft.print(text);
}

void screenClearAll() {
  tft.fillScreen(TFT_BLACK);
}

void screenLoading() {
  screenClearAll();
  screenPrint(2, "AYN");
  screenPrint(3, "Loading...");
}

void screenShowAPMode() {
  screenClearAll();
  screenPrint(0, "AP Mode");
  screenPrint(1, WiFi.softAPIP().toString());
  screenPrint(2, AP_SSID);
  screenPrint(3, "Waiting WiFi...");
}

void screenShowConnecting(const String& ssid) {
  screenClearAll();
  screenPrint(0, "Connecting...");
  screenPrint(1, ssid);
}

void screenShowConnected(const String& ssid, const String& ip) {
  screenClearAll();
  screenPrint(0, "WiFi OK");
  screenPrint(1, ssid);
  screenPrint(2, ip);
  screenPrint(3, rpiConnected ? "RPI: Connected" : "RPI: Waiting...");
}

void screenShowFailed() {
  screenClearAll();
  screenPrint(0, "WiFi Failed");
  screenPrint(1, "AP Mode Active");
  screenPrint(2, WiFi.softAPIP().toString());
}

// ✅ محدّثة: بتعرض حالة الـ WiFi والـ RPI على الشاشة دايماً
void screenUpdateRpiStatus() {
  if (wifiState == WiFiState::CONNECTED) {
    screenPrint(3, rpiConnected ? "RPI: Connected" : "RPI: Waiting...");
  }
}

// ✅ دالة جديدة: بتعرض على الشاشة لو الـ WiFi اتقطع
void screenShowWifiLost() {
  screenClearAll();
  screenPrint(0, "WiFi Lost!");
  screenPrint(1, "Retrying...");
  screenPrint(2, WiFi.softAPIP().toString());
  screenPrint(3, "RPI: Disconnected");
}

// =======================================================
// ================= BUZZER ==============================
// =======================================================

struct BuzzerTask {
  bool     active   = false;
  uint8_t  count    = 0;
  uint8_t  current  = 0;
  uint16_t duration = 0;
  bool     phase    = false;
  unsigned long lastToggle = 0;
};

BuzzerTask buzzer;

void buzzerBeepAsync(uint8_t count, uint16_t duration) {
  buzzer.active     = true;
  buzzer.count      = count * 2;
  buzzer.current    = 0;
  buzzer.duration   = duration;
  buzzer.phase      = true;
  buzzer.lastToggle = millis();
  digitalWrite(BUZZER_PIN, BUZZER_ON);
}

void buzzerUpdate() {
  if (!buzzer.active) return;
  if (alarmState)     return;

  if (millis() - buzzer.lastToggle >= buzzer.duration) {
    buzzer.lastToggle = millis();
    buzzer.current++;

    if (buzzer.current >= buzzer.count) {
      buzzer.active = false;
      digitalWrite(BUZZER_PIN, BUZZER_OFF);
      return;
    }

    buzzer.phase = !buzzer.phase;
    digitalWrite(BUZZER_PIN, buzzer.phase ? BUZZER_ON : BUZZER_OFF);
  }
}

// =======================================================
// ================= EEPROM ==============================
// =======================================================

void saveWiFi(const String& ssid, const String& pass) {
  EEPROM.write(WIFI_FLAG_ADDR, 0xAB);
  for (int i = 0; i < 64; i++)
    EEPROM.write(SSID_ADDR + i, i < (int)ssid.length() ? ssid[i] : 0);
  for (int i = 0; i < 64; i++)
    EEPROM.write(PASS_ADDR + i, i < (int)pass.length() ? pass[i] : 0);
  EEPROM.commit();
}

bool readWiFi(String& ssid, String& pass) {
  if (EEPROM.read(WIFI_FLAG_ADDR) != 0xAB) return false;
  char s[65], p[65];
  for (int i = 0; i < 64; i++) s[i] = (char)EEPROM.read(SSID_ADDR + i);
  for (int i = 0; i < 64; i++) p[i] = (char)EEPROM.read(PASS_ADDR + i);
  s[64] = '\0'; p[64] = '\0';
  ssid = String(s); pass = String(p);
  return (ssid.length() > 0);
}

void clearWiFi() {
  EEPROM.write(WIFI_FLAG_ADDR, 0);
  for (int i = 1; i < EEPROM_SIZE; i++) EEPROM.write(i, 0);
  EEPROM.commit();
}

// =======================================================
// ================= SERIAL REPORTING ====================
// =======================================================

void serialReport() {
  Serial.println("---AYN_STATUS_BEGIN---");
  Serial.println("AYN_CONNECTED:TRUE");
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WIFI_STATUS:CONNECTED");
    Serial.println("WIFI_SSID:" + WiFi.SSID());
    Serial.println("WIFI_IP:" + WiFi.localIP().toString());
  } else {
    Serial.println("WIFI_STATUS:DISCONNECTED");
    Serial.println("WIFI_SSID:NONE");
    Serial.println("WIFI_IP:NONE");
  }
  Serial.println("AP_IP:" + WiFi.softAPIP().toString());
  Serial.println("RPI_STATUS:" + String(rpiConnected ? "CONNECTED" : "DISCONNECTED"));
  Serial.println("---AYN_STATUS_END---");
}

void sendCredentialsToRpi() {
  if (WiFi.status() != WL_CONNECTED) return;
  String ssid = WiFi.SSID();
  String ip   = WiFi.localIP().toString();

  String storedSSID, storedPass;
  if (pendingPass.length() == 0) {
    readWiFi(storedSSID, storedPass);
  } else {
    storedPass = pendingPass;
  }

  Serial.println("WIFI_CREDENTIALS:" + ssid + "," + storedPass + "," + ip);
}

// =======================================================
// ================= WIFI STATE MACHINE ==================
// =======================================================

void startAPMode() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS);
  delay(100);
}

void beginConnect(const String& ssid, const String& pass) {
  wifiState            = WiFiState::CONNECTING;
  wifiConnectStartTime = millis();
  WiFi.disconnect(false);
  delay(100);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS);
  WiFi.begin(ssid.c_str(), pass.c_str());
  screenShowConnecting(ssid);
  Serial.println("WIFI_CONNECTING:" + ssid);
}

void wifiStateMachineUpdate() {
  switch (wifiState) {

    case WiFiState::IDLE:
    case WiFiState::AP_ONLY: {
      if (connectRequested) {
        connectRequested = false;
        beginConnect(pendingSSID, pendingPass);
      } else if (millis() - lastWifiRetry > WIFI_RETRY_INTERVAL_MS) {
        lastWifiRetry = millis();
        String ssid, pass;
        if (readWiFi(ssid, pass)) beginConnect(ssid, pass);
      }
      break;
    }

    case WiFiState::CONNECTING: {
      if (WiFi.status() == WL_CONNECTED) {
        wifiState        = WiFiState::CONNECTED;
        wifiWasConnected = true;  // ✅
        String ip   = WiFi.localIP().toString();
        String ssid = WiFi.SSID();
        screenShowConnected(ssid, ip);
        buzzerBeepAsync(2, 150);
        Serial.println("ESP_STATUS:CONNECTED");
        sendCredentialsToRpi();
        rpiNotifyPending = true;
        lastRpiNotify    = 0;
      } else if (millis() - wifiConnectStartTime > WIFI_CONNECT_TIMEOUT_MS) {
        wifiState = WiFiState::FAILED;
        screenShowFailed();
        Serial.println("ESP_STATUS:DISCONNECTED");
        lastWifiRetry = millis();
      }
      break;
    }

    case WiFiState::CONNECTED: {
      if (connectRequested) {
        connectRequested = false;
        rpiConnected     = false;
        beginConnect(pendingSSID, pendingPass);
        break;
      }
      if (millis() - lastWifiCheck > WIFI_CHECK_INTERVAL_MS) {
        lastWifiCheck = millis();
        if (WiFi.status() != WL_CONNECTED) {
          // ✅ بنبعت للـ Pi إن الـ WiFi اتقطع فوراً
          wifiState    = WiFiState::FAILED;
          rpiConnected = false;
          wifiWasConnected = false;
          screenShowWifiLost();
          Serial.println("WIFI_LOST");
          Serial.println("ESP_STATUS:DISCONNECTED");  // ✅ الـ Pi هيسمعها ويفصل برضه
          lastWifiRetry = millis();
        }
      }
      break;
    }

    case WiFiState::FAILED: {
      if (connectRequested) {
        connectRequested = false;
        beginConnect(pendingSSID, pendingPass);
        break;
      }
      if (millis() - lastWifiRetry > WIFI_RETRY_INTERVAL_MS) {
        lastWifiRetry = millis();
        String ssid, pass;
        if (readWiFi(ssid, pass)) {
          beginConnect(ssid, pass);
        } else {
          wifiState = WiFiState::AP_ONLY;
          screenShowAPMode();
        }
      }
      break;
    }
  }
}

// =======================================================
// ================= WEB HANDLERS ========================
// =======================================================

void handleRoot() { server.send(200, "text/html", htmlPage); }

void handleStatus() {
  bool connected = (WiFi.status() == WL_CONNECTED);
  String json = "{\"connected\":" + String(connected ? "true" : "false") +
                ",\"ssid\":\"" + WiFi.SSID() +
                "\",\"ip\":\"" + WiFi.localIP().toString() +
                "\",\"rpi_connected\":" + String(rpiConnected ? "true" : "false") + "}";
  server.send(200, "application/json", json);
}

void handleConnect() {
  if (!server.hasArg("ssid") || !server.hasArg("password")) {
    server.send(400, "text/plain", "Missing parameters");
    return;
  }
  pendingSSID      = server.arg("ssid");
  pendingPass      = server.arg("password");
  connectRequested = true;
  saveWiFi(pendingSSID, pendingPass);
  server.send(200, "text/plain", "Connecting");
}

void handleDisconnect() {
  WiFi.disconnect(true);
  clearWiFi();
  wifiState     = WiFiState::AP_ONLY;
  rpiConnected  = false;
  lastWifiRetry = millis();
  screenShowAPMode();
  server.send(200, "text/plain", "Disconnected");
  Serial.println("WIFI_DISCONNECTED:USER_REQUEST");
  Serial.println("ESP_STATUS:DISCONNECTED");
}

void handleRpiConnected() {
  rpiConnected     = true;
  rpiNotifyPending = false;
  screenUpdateRpiStatus();
  Serial.println("RPI_CONFIRMED:CONNECTED");
  server.send(200, "text/plain", "OK");
}

// =======================================================
// ================= ALARM ===============================
// =======================================================

struct AlarmTask {
  unsigned long lastToggle = 0;
  bool          phase      = false;
};

AlarmTask alarmTask;

void alarmUpdate() {
  if (!alarmState) return;
  if (millis() - alarmTask.lastToggle >= 120) {
    alarmTask.lastToggle = millis();
    alarmTask.phase      = !alarmTask.phase;
    digitalWrite(BUZZER_PIN, alarmTask.phase ? BUZZER_ON : BUZZER_OFF);
  }
}

// =======================================================
// ================= FIRESTORE ===========================
// =======================================================

void fetchAndStorePhoneNumbers() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient https;
  https.setReuse(false);

  if (!https.begin(client, FIRESTORE_URL)) {
    Serial.println("Firestore: begin failed");
    return;
  }

  int httpCode = https.GET();

  if (httpCode != 200) {
    Serial.println("Firestore HTTP error: " + String(httpCode));
    Serial.println(https.getString());
    https.end();
    return;
  }

  String payload = https.getString();
  https.end();

  DynamicJsonDocument doc(8192);

  if (deserializeJson(doc, payload)) {
    Serial.println("Firestore: JSON parse error");
    return;
  }

  phoneCount = 0;

  JsonArray documents = doc["documents"].as<JsonArray>();

  for (JsonObject document : documents) {
    if (phoneCount >= MAX_PHONE_NUMBERS) break;

    JsonObject fields = document["fields"];

    if (!fields.containsKey("phoneNumber")) continue;

    JsonObject phoneField = fields["phoneNumber"];

    String phone = "";
    if (phoneField.containsKey("stringValue"))
      phone = phoneField["stringValue"].as<String>();
    else if (phoneField.containsKey("integerValue"))
      phone = phoneField["integerValue"].as<String>();

    if (phone.length() > 0) {
      phoneNumbers[phoneCount++] = phone;
    }
  }

  Serial.println("Firestore: fetched " + String(phoneCount) + " caregiver(s)");
  for (int i = 0; i < phoneCount; i++) {
    Serial.println("  [" + String(i) + "] " + phoneNumbers[i]);
  }

  if (phoneCount > 0) {
    screenPrint(5, phoneNumbers[0]);
  } else {
    screenPrint(5, "No caregivers");
  }
}

void firestoreUpdate() {
  if (wifiState != WiFiState::CONNECTED) return;

  if (millis() - lastFirestoreFetch > FIRESTORE_FETCH_MS) {
    lastFirestoreFetch = millis();
    fetchAndStorePhoneNumbers();
  }
}

// =======================================================
// ================= SETUP ===============================
// =======================================================

void setup() {
  Serial.begin(115200);

  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, BUZZER_OFF);

  attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), handleButtonInterrupt, FALLING);

  EEPROM.begin(EEPROM_SIZE);

  screenInit();
  screenLoading();

  startAPMode();
  screenShowAPMode();

  server.on("/",              handleRoot);
  server.on("/connect",       handleConnect);
  server.on("/disconnect",    handleDisconnect);
  server.on("/status",        handleStatus);
  server.on("/rpi_connected", handleRpiConnected);
  server.begin();

  Serial.println("ESP_READY");
  serialReport();

  String ssid, pass;
  if (readWiFi(ssid, pass)) {
    pendingSSID      = ssid;
    pendingPass      = pass;
    connectRequested = true;
  } else {
    wifiState = WiFiState::AP_ONLY;
  }
}

// =======================================================
// ================= LOOP ================================
// =======================================================

void loop() {
  server.handleClient();
  wifiStateMachineUpdate();
  buzzerUpdate();
  alarmUpdate();
  firestoreUpdate();

  // Serial commands from Raspberry Pi
  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();

    if      (cmd == "BUZZER_ON")       { alarmState = true;  digitalWrite(BUZZER_PIN, BUZZER_ON); }
    else if (cmd == "BUZZER_OFF")      { alarmState = false; digitalWrite(BUZZER_PIN, BUZZER_OFF); }
    else if (cmd == "ALARM_ON")        { alarmState = true; }
    else if (cmd == "ALARM_OFF")       { alarmState = false; digitalWrite(BUZZER_PIN, BUZZER_OFF); }
    else if (cmd == "STATUS")          { serialReport(); }
    else if (cmd == "GET_WIFI_STATUS") { serialReport(); sendCredentialsToRpi(); }
    else if (cmd == "RPI_CONNECTED")   {
      rpiConnected     = true;
      rpiNotifyPending = false;
      screenUpdateRpiStatus();
      Serial.println("RPI_CONFIRMED:CONNECTED");
    }
    else if (cmd == "RPI_DISCONNECTED") {
      rpiConnected = false;
      screenUpdateRpiStatus();
      Serial.println("RPI_CONFIRMED:DISCONNECTED");
    }
    else if (cmd == "CLEAR_WIFI") {
      clearWiFi();
      WiFi.disconnect(true);
      wifiState    = WiFiState::AP_ONLY;
      rpiConnected = false;
      screenShowAPMode();
    }
  }

  // Button ISR
  if (buttonPressed) {
    buttonPressed = false;
    screenPrint(4, "BTN Pressed");
    buzzerBeepAsync(1, 150);
    Serial.println("BTN_PRESS");
  }

  // Periodic serial status
  if (millis() - lastSerialStatus > SERIAL_STATUS_INTERVAL_MS) {
    lastSerialStatus = millis();
    serialReport();
  }
}
