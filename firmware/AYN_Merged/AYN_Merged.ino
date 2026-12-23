// Repository preparation: use a private local header or the placeholder example.
#if __has_include("config.local.h")
#include "config.local.h"
#else
#include "config.example.h"
#endif

// ==========================================================================
// ========================  AYN MERGED FIRMWARE  ===========================
// ==========================================================================
//
//  Hardware : ESP32 + LILYGO T-A7608SA-H (4G/GPS module)
//
//  Features :
//    - WiFi Access Point + Web configuration page
//    - TFT display (TFT_eSPI)
//    - Button input (interrupt-driven)
//    - Non-blocking buzzer / alarm
//    - Raspberry Pi handshake via Serial
//    - GSM SMS sending  (calling REMOVED)
//    - GPS reading (AT+CGNSSINFO + NMEA)
//    - Firestore REST integration:
//        - Caregiver phone list  (existing)
//        - Command / control document  (NEW)
//
//  Engineering assumptions documented throughout.
//
// ==========================================================================

// ------------------------------------------------------------------
// COUNTRY SELECTION  (comment out the one you don't need)
// ------------------------------------------------------------------
#define COUNTRY_EGYPT
// #define COUNTRY_SAUDI

#ifdef COUNTRY_EGYPT
  #define COUNTRY_CODE     "+20"
  #define LOCAL_PREFIX_LEN  1    // strip leading '0'
#endif

#ifdef COUNTRY_SAUDI
  #define COUNTRY_CODE     "+966"
  #define LOCAL_PREFIX_LEN  1    // strip leading '0'
#endif

// ==========================================================================
// =====================  INCLUDES  =========================================
// ==========================================================================

#include <WiFi.h>
#include <WebServer.h>
#include <EEPROM.h>
#include <TFT_eSPI.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <HardwareSerial.h>
#include "webPage.h"

// ==========================================================================
// =====================  PIN DEFINITIONS  ==================================
// ==========================================================================

// ── Main-board pins ──
#define BUTTON_PIN        32
#define BUZZER_PIN        19
#define BUZZER_ON         LOW
#define BUZZER_OFF        HIGH

// ── GSM/GPS module pins ──
#define MODEM_RX          27
#define MODEM_TX          26
#define MODEM_PWRKEY       4
#define MODEM_POWERON     12
#define GPS_RX            34
#define GPS_TX            33

// ==========================================================================
// =====================  DISPLAY CONSTANTS  ================================
// ==========================================================================

#define TOTAL_LINES       7
#define LINE_HEIGHT       40
#define FONT_USED         4

// ==========================================================================
// =====================  EEPROM  ===========================================
// ==========================================================================

#define EEPROM_SIZE        150
#define WIFI_FLAG_ADDR       0
#define SSID_ADDR            1
#define PASS_ADDR           65

// ==========================================================================
// =====================  TIMING CONSTANTS  =================================
// ==========================================================================

#define WIFI_CONNECT_TIMEOUT_MS       15000
#define WIFI_RETRY_INTERVAL_MS        30000
#define SERIAL_STATUS_INTERVAL_MS      5000
#define WIFI_CHECK_INTERVAL_MS         5000
#define RPI_STATUS_CHECK_INTERVAL_MS  10000
#define RPI_NOTIFY_RETRY_INTERVAL_MS  15000

// Firestore timing
#define FIRESTORE_PHONE_FETCH_MS      60000   // caregiver phone list
#define FIRESTORE_CMD_FETCH_MS        10000   // command/control document

// GPS
#define GPS_POLL_INTERVAL_MS           3000

// ==========================================================================
// =====================  FIRESTORE URLS  ===================================
// ==========================================================================

// Existing caregiver phone list collection
#define FIRESTORE_PHONES_URL \
  AYN_FIRESTORE_PHONES_URL

// NEW: single command/control document
#define FIRESTORE_CMD_URL \
  AYN_FIRESTORE_CMD_URL

// ==========================================================================
// =====================  FIRESTORE DOCUMENT STRUCTURE  =====================
// ==========================================================================
//
//  Firestore path: Embedded_System_work / controller
//
//  Fields (all flat — avoids deep nesting on ESP32):
//
//    command        : string  "idle" | "buzz" | "display" | "send_sms" | "gps_sms"
//    display_text   : string  (shown on TFT line 6 when command == "display")
//    buzzer         : bool    (true = continuous alarm; false = off)
//    button_override: bool    (true = simulate a button press)
//    sms_number     : string  phone number (local or international)
//    sms_message    : string  message body
//    sms_send       : bool    (true = trigger SMS; reset to false after sending)
//
//    [status — written BY device, not read]:
//    last_update    : string  (optional, for logging)
//    device_state   : string  "ok" | "gps_fixed" | "error"
//
// ==========================================================================

// ==========================================================================
// =====================  GLOBALS — PHONE LIST  =============================
// ==========================================================================

#define MAX_PHONE_NUMBERS 20
String phoneNumbers[MAX_PHONE_NUMBERS];
int    phoneCount = 0;

unsigned long lastPhoneFetch = 0;

// ==========================================================================
// =====================  GLOBALS — FIRESTORE CMD  ==========================
// ==========================================================================

unsigned long lastCmdFetch    = 0;
bool          smsSentFlag     = false;   // prevents re-sending until sms_send resets

// ==========================================================================
// =====================  WIFI STATE MACHINE  ================================
// ==========================================================================

enum class WiFiState {
  IDLE, CONNECTING, CONNECTED, FAILED, AP_ONLY
};

WiFiState wifiState           = WiFiState::IDLE;
unsigned long wifiConnectStart = 0;
unsigned long lastWifiRetry    = 0;
unsigned long lastSerialStatus = 0;
unsigned long lastWifiCheck    = 0;

String pendingSSID      = "";
String pendingPass      = "";
bool   connectRequested = false;
bool   wifiWasConnected = false;

// ==========================================================================
// =====================  RASPBERRY PI  =====================================
// ==========================================================================

bool          rpiConnected     = false;
unsigned long lastRpiCheck     = 0;
unsigned long lastRpiNotify    = 0;
bool          rpiNotifyPending = false;

// ==========================================================================
// =====================  HARDWARE OBJECTS  =================================
// ==========================================================================

TFT_eSPI      tft = TFT_eSPI();
WebServer     server(80);
HardwareSerial modemSerial(1);   // GSM/GPS modem
HardwareSerial gpsSerial(2);     // dedicated GPS UART

// ==========================================================================
// =====================  BUTTON  ===========================================
// ==========================================================================

volatile bool buttonPressed = false;

void IRAM_ATTR handleButtonInterrupt() {
  buttonPressed = true;
}

// ==========================================================================
// =====================  AP CREDENTIALS  ===================================
// ==========================================================================

const char* AP_SSID = "Ayn";
const char* AP_PASS = AYN_AP_PASSWORD;

// ==========================================================================
// =====================  GPS STATE  ========================================
// ==========================================================================

volatile float  gpsLat        = 0;
volatile float  gpsLon        = 0;
volatile bool   gpsFixed      = false;
unsigned long   gpsFixTime    = 0;
unsigned long   lastGpsPoll   = 0;
int             gpsPollAttempt = 0;
String          gpsBuffer     = "";

// ==========================================================================
// =====================  MODEM BUFFER  =====================================
// ==========================================================================

String modemBuffer = "";

// ══════════════════════════════════════════════════════════════════════════
//                         UTILITY — PHONE NUMBER
// ══════════════════════════════════════════════════════════════════════════

/**
 * normalisePhone()
 * Converts any local or partial number to international format.
 *
 *  Input examples → output:
 *    "REPLACE_WITH_PHONE_NUMBER"  → "+20XXXXXXXXXX"   (Egypt, strip leading 0, prepend +20)
 *    "REPLACE_WITH_PHONE_NUMBER"   → "+20XXXXXXXXXX"   (Egypt, no leading 0)
 *    "+20XXXXXXXXXX"→ "+20XXXXXXXXXX"   (already correct, untouched)
 *    "REPLACE_WITH_PHONE_NUMBER"→"+20XXXXXXXXXX"   (00-prefix stripped)
 */
String normalisePhone(String number) {
  number.trim();

  // Already correct international format
  if (number.startsWith("+")) return number;

  // 00-prefixed international format → convert to +
  if (number.startsWith("00")) return "+" + number.substring(2);

  // Local number with leading zero → strip zero, prepend country code
  if (number.startsWith("0")) return String(COUNTRY_CODE) + number.substring(1);

  // Local number without leading zero
  return String(COUNTRY_CODE) + number;
}

// ==========================================================================
// =====================  SCREEN  ===========================================
// ==========================================================================

void screenInit() {
  tft.init();
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);
  tft.setTextFont(FONT_USED);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

int getLineY(uint8_t line) { return line * LINE_HEIGHT; }

void screenPrint(uint8_t line, const String& text) {
  if (line >= TOTAL_LINES) return;
  int y = getLineY(line);
  tft.fillRect(0, y, tft.width(), LINE_HEIGHT, TFT_BLACK);
  tft.setCursor(0, y);
  tft.print(text);
}

void screenClearAll()  { tft.fillScreen(TFT_BLACK); }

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

void screenUpdateRpiStatus() {
  if (wifiState == WiFiState::CONNECTED) {
    screenPrint(3, rpiConnected ? "RPI: Connected" : "RPI: Waiting...");
  }
}

void screenShowWifiLost() {
  screenClearAll();
  screenPrint(0, "WiFi Lost!");
  screenPrint(1, "Retrying...");
  screenPrint(2, WiFi.softAPIP().toString());
  screenPrint(3, "RPI: Disconnected");
}

// ==========================================================================
// =====================  BUZZER (NON-BLOCKING)  ============================
// ==========================================================================

struct BuzzerTask {
  bool     active    = false;
  uint8_t  count     = 0;
  uint8_t  current   = 0;
  uint16_t duration  = 0;
  bool     phase     = false;
  unsigned long lastToggle = 0;
};

BuzzerTask buzzer;
bool       alarmState = false;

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
  if (alarmState)     return;   // alarm takes priority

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

// ==========================================================================
// =====================  ALARM (NON-BLOCKING)  =============================
// ==========================================================================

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

// ==========================================================================
// =====================  EEPROM  ===========================================
// ==========================================================================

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

// ==========================================================================
// =====================  SERIAL REPORTING  =================================
// ==========================================================================

void serialReport() {
  Serial.println("---AYN_STATUS_BEGIN---");
  Serial.println("AYN_CONNECTED:TRUE");
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WIFI_STATUS:CONNECTED");
    Serial.println("WIFI_SSID:" + WiFi.SSID());
    Serial.println("WIFI_IP:"  + WiFi.localIP().toString());
  } else {
    Serial.println("WIFI_STATUS:DISCONNECTED");
    Serial.println("WIFI_SSID:NONE");
    Serial.println("WIFI_IP:NONE");
  }
  Serial.println("AP_IP:" + WiFi.softAPIP().toString());
  Serial.println("RPI_STATUS:" + String(rpiConnected ? "CONNECTED" : "DISCONNECTED"));
  Serial.println("GPS_FIXED:"  + String(gpsFixed     ? "YES"       : "NO"));
  if (gpsFixed) {
    Serial.printf("GPS_LAT:%.6f\n", (float)gpsLat);
    Serial.printf("GPS_LON:%.6f\n", (float)gpsLon);
  }
  Serial.println("---AYN_STATUS_END---");
}

void sendCredentialsToRpi() {
  if (WiFi.status() != WL_CONNECTED) return;
  String ssid = WiFi.SSID();
  String ip   = WiFi.localIP().toString();
  String storedSSID, storedPass;
  if (pendingPass.length() == 0) readWiFi(storedSSID, storedPass);
  else storedPass = pendingPass;
  Serial.println("WIFI_CREDENTIALS:" + ssid + "," + storedPass + "," + ip);
}

// ==========================================================================
// =====================  WIFI STATE MACHINE  ================================
// ==========================================================================

void startAPMode() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS);
  delay(100);
}

void beginConnect(const String& ssid, const String& pass) {
  wifiState       = WiFiState::CONNECTING;
  wifiConnectStart = millis();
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
        wifiWasConnected = true;
        String ip   = WiFi.localIP().toString();
        String ssid = WiFi.SSID();
        screenShowConnected(ssid, ip);
        buzzerBeepAsync(2, 150);
        Serial.println("ESP_STATUS:CONNECTED");
        sendCredentialsToRpi();
        rpiNotifyPending = true;
        lastRpiNotify    = 0;
      } else if (millis() - wifiConnectStart > WIFI_CONNECT_TIMEOUT_MS) {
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
      // RPI notify retry
      if (rpiNotifyPending && millis() - lastRpiNotify > RPI_NOTIFY_RETRY_INTERVAL_MS) {
        lastRpiNotify = millis();
        sendCredentialsToRpi();
      }
      // Periodic WiFi status check
      if (millis() - lastWifiCheck > WIFI_CHECK_INTERVAL_MS) {
        lastWifiCheck = millis();
        if (WiFi.status() != WL_CONNECTED) {
          wifiState        = WiFiState::FAILED;
          rpiConnected     = false;
          wifiWasConnected = false;
          screenShowWifiLost();
          Serial.println("WIFI_LOST");
          Serial.println("ESP_STATUS:DISCONNECTED");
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
        if (readWiFi(ssid, pass)) beginConnect(ssid, pass);
        else {
          wifiState = WiFiState::AP_ONLY;
          screenShowAPMode();
        }
      }
      break;
    }
  }
}

// ==========================================================================
// =====================  WEB HANDLERS  =====================================
// ==========================================================================

void handleRoot()       { server.send(200, "text/html",       htmlPage); }

void handleStatus() {
  bool connected = (WiFi.status() == WL_CONNECTED);
  String json = "{\"connected\":"    + String(connected ? "true" : "false")  +
                ",\"ssid\":\""       + WiFi.SSID()                          +
                "\",\"ip\":\""       + WiFi.localIP().toString()             +
                "\",\"rpi_connected\":" + String(rpiConnected ? "true" : "false") +
                ",\"gps_fixed\":"    + String(gpsFixed ? "true" : "false")   + "}";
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
  wifiState    = WiFiState::AP_ONLY;
  rpiConnected = false;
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

// ==========================================================================
// =====================  GSM — AT COMMAND HELPER  ==========================
// ==========================================================================

/**
 * sendAT()
 * Sends an AT command and waits up to `timeout` ms for OK/ERROR.
 * Note: this function contains short internal delay(5) loops — acceptable
 * only inside modem init (setup). In loop(), GPS poll uses its own timing.
 */
String sendAT(const String& cmd, int timeout) {
  while (modemSerial.available()) modemSerial.read();
  modemSerial.println(cmd);
  String response = "";
  unsigned long t = millis();
  while (millis() - t < (unsigned long)timeout) {
    while (modemSerial.available()) response += (char)modemSerial.read();
    if (response.indexOf("OK") != -1 || response.indexOf("ERROR") != -1) break;
    delay(5);
  }
  return response;
}

// ==========================================================================
// =====================  GSM — SMS  ========================================
// ==========================================================================

/**
 * sendSMS()
 * Sends an SMS via the A7608 modem.
 * The function has unavoidable blocking waits (modem protocol),
 * but they are bounded and short relative to user expectations.
 * Number is normalised to international format before sending.
 */
void sendSMS(const String& rawNumber, const String& message) {
  String number = normalisePhone(rawNumber);
  Serial.println("[SMS] Sending to: " + number);

  modemBuffer = "";
  while (modemSerial.available()) modemSerial.read();
  delay(200);

  // Ensure GSM text mode & encoding
  modemSerial.println("AT+CMGF=1");   delay(300);
  modemSerial.println("AT+CSCS=\"GSM\""); delay(300);
  while (modemSerial.available()) modemSerial.read();

  modemSerial.print("AT+CMGS=\"" + number + "\"\r");

  // Wait for '>' prompt — bounded by 10 s
  unsigned long t = millis();
  String resp = "";
  bool gotPrompt = false;
  while (millis() - t < 10000) {
    while (modemSerial.available()) {
      char c = modemSerial.read();
      resp += c;
      if (c == '>') { gotPrompt = true; break; }
    }
    if (gotPrompt) break;
    delay(10);
  }

  if (!gotPrompt) {
    Serial.println("[SMS] No '>' prompt! Response: " + resp);
    return;
  }

  delay(300);
  modemSerial.print(message);
  delay(500);
  modemSerial.write(0x1A);  // Ctrl+Z  — send

  // Wait for +CMGS confirmation — bounded by 20 s
  resp = "";
  t    = millis();
  while (millis() - t < 20000) {
    while (modemSerial.available()) resp += (char)modemSerial.read();
    if (resp.indexOf("+CMGS:") != -1) {
      Serial.println("[SMS] Sent OK!");
      while (modemSerial.available()) modemSerial.read();
      modemBuffer = "";
      return;
    }
    if (resp.indexOf("ERROR") != -1) {
      Serial.println("[SMS] Failed: " + resp);
      modemBuffer = "";
      return;
    }
    delay(50);
  }
  Serial.println("[SMS] Timeout. Last modem response: " + resp);
}

// ==========================================================================
// =====================  GPS  ==============================================
// ==========================================================================

/**
 * parseCGNSSINFO()
 * Parses the +CGNSSINFO AT response.
 * Scans fields for a valid (lat, N/S, lon, E/W) pattern.
 */
bool parseCGNSSINFO(const String& info, float& outLat, float& outLon) {
  int dataStart = info.indexOf("+CGNSSINFO:") + 11;
  if (dataStart < 11) return false;

  String data = info.substring(dataStart);
  data.trim();

  String fields[20];
  int fieldCount = 0, start = 0;
  for (int i = 0; i <= (int)data.length() && fieldCount < 20; i++) {
    if (i == (int)data.length() || data[i] == ',') {
      fields[fieldCount] = data.substring(start, i);
      fields[fieldCount].trim();
      fieldCount++;
      start = i + 1;
    }
  }

  for (int i = 0; i <= fieldCount - 4; i++) {
    float rawLat = fields[i].toFloat();
    if (rawLat <= 0 || fields[i].length() < 4) continue;

    char latDir = (fields[i+1].length() > 0) ? fields[i+1].charAt(0) : 0;
    if (latDir != 'N' && latDir != 'S') continue;

    float rawLon = fields[i+2].toFloat();
    if (rawLon <= 0 || fields[i+2].length() < 4) continue;

    char lonDir = (fields[i+3].length() > 0) ? fields[i+3].charAt(0) : 0;
    if (lonDir != 'E' && lonDir != 'W') continue;

    // AT+CGNSSINFO returns decimal degrees directly
    float newLat = (latDir == 'S') ? -rawLat : rawLat;
    float newLon = (lonDir == 'W') ? -rawLon : rawLon;

    if (newLat == 0.0f && newLon == 0.0f) continue;
    outLat = newLat;
    outLon = newLon;
    return true;
  }
  return false;
}

/**
 * parseNMEA()
 * Parses $GPRMC / $GNRMC NMEA sentences from GPS hardware UART.
 */
void parseNMEA(const String& sentence) {
  if (!sentence.startsWith("$GPRMC") && !sentence.startsWith("$GNRMC")) return;

  int idx[12]; int n = 0;
  idx[n++] = 0;
  for (int i = 0; i < (int)sentence.length() && n < 12; i++)
    if (sentence[i] == ',') idx[n++] = i + 1;

  if (n < 9) return;
  if (sentence.charAt(idx[2]) != 'A') return;  // not active

  float rawLat = sentence.substring(idx[3], idx[4]-1).toFloat();
  char  latDir = sentence.charAt(idx[4]);
  float rawLon = sentence.substring(idx[5], idx[6]-1).toFloat();
  char  lonDir = sentence.charAt(idx[6]);

  // NMEA uses DDMM.MMMMM — convert to decimal degrees
  int latDeg = (int)(rawLat / 100);
  int lonDeg = (int)(rawLon / 100);
  float newLat = latDeg + (rawLat - latDeg * 100) / 60.0f;
  float newLon = lonDeg + (rawLon - lonDeg * 100) / 60.0f;
  if (latDir == 'S') newLat = -newLat;
  if (lonDir == 'W') newLon = -newLon;

  if (newLat == 0.0f && newLon == 0.0f) return;

  bool wasFixed = gpsFixed;
  gpsLat     = newLat;
  gpsLon     = newLon;
  gpsFixed   = true;
  gpsFixTime = millis();

  if (!wasFixed) {
    Serial.println();
    Serial.println("=== GPS FIX (NMEA) ===");
    Serial.printf("  LAT : %.6f\n", (float)gpsLat);
    Serial.printf("  LON : %.6f\n", (float)gpsLon);
    Serial.printf("  Link: https://maps.google.com/?q=%.6f,%.6f\n", (float)gpsLat, (float)gpsLon);
    screenPrint(4, "GPS: Fixed!");
  }
}

/**
 * pollGPSOnce()
 * Non-blocking GPS poll via AT+CGNSSINFO.
 * sendAT() has internal delay(5) loops which are acceptable here;
 * the poll interval (GPS_POLL_INTERVAL_MS) keeps overall timing safe.
 */
void pollGPSOnce() {
  if (gpsFixed) return;
  gpsPollAttempt++;
  String info = sendAT("AT+CGNSSINFO", 3000);
  if (gpsFixed) return;  // NMEA may have fixed while waiting

  if (gpsPollAttempt <= 5 || gpsPollAttempt % 10 == 0)
    Serial.println("  [GPS poll #" + String(gpsPollAttempt) + "] " + info);

  if (info.indexOf("+CGNSSINFO:") == -1) return;

  float newLat = 0, newLon = 0;
  if (!parseCGNSSINFO(info, newLat, newLon)) return;
  if (gpsFixed) return;

  gpsLat     = newLat;
  gpsLon     = newLon;
  gpsFixed   = true;
  gpsFixTime = millis();

  Serial.println();
  Serial.println("=== GPS FIX (AT) ===");
  Serial.printf("  LAT : %.6f\n", (float)gpsLat);
  Serial.printf("  LON : %.6f\n", (float)gpsLon);
  Serial.printf("  Link: https://maps.google.com/?q=%.6f,%.6f\n", (float)gpsLat, (float)gpsLon);
  screenPrint(4, "GPS: Fixed!");
}

/**
 * sendLocationSMS()
 * Sends current GPS coordinates as a Google Maps link via SMS.
 * Target number comes from phoneNumbers[0] (first caregiver).
 */
void sendLocationSMS() {
  if (!gpsFixed) {
    Serial.println("[GPS] No fix yet — " + String(gpsPollAttempt) + " attempts.");
    return;
  }
  if (phoneCount == 0) {
    Serial.println("[GPS] No caregiver phone on file.");
    return;
  }

  char latStr[16], lonStr[16];
  dtostrf((float)gpsLat, 1, 6, latStr);
  dtostrf((float)gpsLon, 1, 6, lonStr);
  String url = "maps.google.com/?q=" + String(latStr) + "," + String(lonStr);

  Serial.println("[GPS] Sending location SMS: " + url);
  sendSMS(phoneNumbers[0], url);
}

/**
 * gpsUpdate()
 * Called every loop() iteration.
 * Handles both NMEA stream and periodic AT poll.
 */
void gpsUpdate() {
  // 1. Consume NMEA sentences from GPS hardware UART
  while (gpsSerial.available()) {
    char c = gpsSerial.read();
    if (c == '\n') {
      parseNMEA(gpsBuffer);
      gpsBuffer = "";
    } else {
      gpsBuffer += c;
    }
  }

  // 2. Periodic AT poll until fix is acquired
  if (!gpsFixed && millis() - lastGpsPoll >= GPS_POLL_INTERVAL_MS) {
    lastGpsPoll = millis();
    pollGPSOnce();
  }
}

/**
 * modemUnsolicitedUpdate()
 * Drains modem serial and handles unsolicited messages.
 * Incoming call notifications are printed but no call action taken
 * (calling functionality removed as required).
 */
void modemUnsolicitedUpdate() {
  while (modemSerial.available()) {
    modemBuffer += (char)modemSerial.read();
  }
  if (modemBuffer.indexOf("+CMTI") != -1) {
    Serial.println("[Modem] New SMS received.");
    modemBuffer = "";
  }
  if (modemBuffer.length() > 300) modemBuffer = "";
}

// ==========================================================================
// =====================  FIRESTORE — PHONE LIST (EXISTING)  ================
// ==========================================================================

void fetchAndStorePhoneNumbers() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure();  // skip cert verify (acceptable for embedded)

  HTTPClient https;
  https.setReuse(false);

  if (!https.begin(client, FIRESTORE_PHONES_URL)) {
    Serial.println("[Firestore/phones] begin() failed");
    return;
  }

  https.setTimeout(8000);
  int httpCode = https.GET();

  if (httpCode != 200) {
    Serial.println("[Firestore/phones] HTTP " + String(httpCode));
    https.end();
    return;
  }

  String payload = https.getString();
  https.end();

  DynamicJsonDocument doc(8192);
  if (deserializeJson(doc, payload)) {
    Serial.println("[Firestore/phones] JSON parse error");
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
    if (phone.length() > 0)
      phoneNumbers[phoneCount++] = normalisePhone(phone);
  }

  Serial.println("[Firestore/phones] fetched " + String(phoneCount) + " caregiver(s)");
  for (int i = 0; i < phoneCount; i++)
    Serial.println("  [" + String(i) + "] " + phoneNumbers[i]);

  screenPrint(5, phoneCount > 0 ? phoneNumbers[0] : "No caregivers");
}

void phoneFetchUpdate() {
  if (wifiState != WiFiState::CONNECTED) return;
  if (millis() - lastPhoneFetch > FIRESTORE_PHONE_FETCH_MS) {
    lastPhoneFetch = millis();
    fetchAndStorePhoneNumbers();
  }
}

// ==========================================
// ========= FIRESTORE SETUP FUNCTION =======
// ==========================================

/**
 * firestoreSetup()
 *
 * Initialises all variables needed for the Firestore command/control
 * integration.  Must be called once from setup(), AFTER WiFi/modem init.
 *
 * The actual HTTP endpoint used is FIRESTORE_CMD_URL (defined above).
 * No persistent HTTP connection is kept open — every sync call opens a
 * fresh HTTPS connection (appropriate for the ESP32 + WiFiClientSecure
 * combination).
 */
void firestoreSetup() {
  lastCmdFetch = 0;       // force immediate first fetch after WiFi connects
  smsSentFlag  = false;   // reset duplicate-send guard

  Serial.println("[Firestore/cmd] Setup complete.");
  Serial.println("[Firestore/cmd] Endpoint: " FIRESTORE_CMD_URL);
  Serial.println("[Firestore/cmd] Poll interval: " + String(FIRESTORE_CMD_FETCH_MS) + " ms");
}

// ==========================================
// ========= FIRESTORE SYNC FUNCTION ========
// ==========================================

/**
 * firestoreCmdSync()
 *
 * Periodically reads the Firestore 'controller' document and maps fields
 * to system actions.  Called from loop() — fully non-blocking at the
 * scheduling level (millis()-gated).  The HTTPS GET itself is synchronous
 * but is bounded by an 8-second timeout.
 *
 * Field → Action mapping:
 *   buzzer         : true  → start continuous alarm
 *                    false → stop alarm
 *   button_override: true  → simulate button press
 *   command        : "buzz"      → buzzerBeepAsync(3, 200)
 *                    "display"  → show display_text on TFT line 6
 *                    "send_sms" → send SMS using sms_number + sms_message
 *                    "gps_sms"  → send GPS coordinates to first caregiver
 *                    "idle"     → no action
 *   sms_send       : true  → send SMS (number from sms_number, msg from sms_message)
 *                            then sets smsSentFlag = true to prevent repeats.
 *                    false → clears smsSentFlag (allows next trigger)
 *
 * Retry logic: on HTTP failure the function returns immediately;
 *              the next call will be at lastCmdFetch + FIRESTORE_CMD_FETCH_MS.
 *              No infinite retry loop is used.
 */
void firestoreCmdSync() {
  if (wifiState != WiFiState::CONNECTED) return;
  if (millis() - lastCmdFetch < FIRESTORE_CMD_FETCH_MS) return;
  lastCmdFetch = millis();

  // ── Open HTTPS connection ──────────────────────────────────────────────
  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient https;
  https.setReuse(false);
  https.setTimeout(8000);

  if (!https.begin(client, FIRESTORE_CMD_URL)) {
    Serial.println("[Firestore/cmd] begin() failed — will retry next cycle");
    return;
  }

  int httpCode = https.GET();
  if (httpCode != 200) {
    Serial.println("[Firestore/cmd] HTTP " + String(httpCode) + " — will retry");
    https.end();
    return;
  }

  String payload = https.getString();
  https.end();

  // ── Parse JSON ─────────────────────────────────────────────────────────
  // Document size: one flat fields object — 2 KB is ample.
  DynamicJsonDocument doc(2048);
  if (deserializeJson(doc, payload) != DeserializationError::Ok) {
    Serial.println("[Firestore/cmd] JSON parse error — will retry");
    return;
  }

  JsonObject fields = doc["fields"];
  if (fields.isNull()) {
    Serial.println("[Firestore/cmd] No 'fields' in response");
    return;
  }

  // ── Helper lambda to safely read a Firestore typed value ───────────────
  // Firestore REST wraps every value: { "stringValue": "..." }
  // or { "booleanValue": true }, etc.

  auto getStr = [&](const char* key) -> String {
    if (!fields.containsKey(key)) return "";
    JsonObject v = fields[key];
    if (v.containsKey("stringValue"))  return v["stringValue"].as<String>();
    if (v.containsKey("integerValue")) return v["integerValue"].as<String>();
    return "";
  };

  auto getBool = [&](const char* key, bool def = false) -> bool {
    if (!fields.containsKey(key)) return def;
    JsonObject v = fields[key];
    if (v.containsKey("booleanValue")) return v["booleanValue"].as<bool>();
    if (v.containsKey("stringValue")) {
      String s = v["stringValue"].as<String>();
      s.toLowerCase();
      return s == "true" || s == "1";
    }
    return def;
  };

  // ── Read fields ────────────────────────────────────────────────────────
  String command      = getStr("command");
  String displayText  = getStr("display_text");
  bool   buzzerField  = getBool("buzzer");
  bool   btnOverride  = getBool("button_override");
  String smsNumber    = getStr("sms_number");
  String smsMessage   = getStr("sms_message");
  bool   smsSend      = getBool("sms_send");

  Serial.println("[Firestore/cmd] cmd=" + command +
                 " buzzer=" + String(buzzerField) +
                 " btnOvr=" + String(btnOverride) +
                 " smsSend=" + String(smsSend));

  // ── 1. Buzzer / Alarm control ──────────────────────────────────────────
  if (buzzerField && !alarmState) {
    alarmState = true;
    Serial.println("[Firestore/cmd] Alarm ON (from Firestore)");
    screenPrint(6, "ALARM!");
  } else if (!buzzerField && alarmState) {
    alarmState = false;
    digitalWrite(BUZZER_PIN, BUZZER_OFF);
    Serial.println("[Firestore/cmd] Alarm OFF (from Firestore)");
    screenPrint(6, "");
  }

  // ── 2. Button override — simulates physical press ──────────────────────
  if (btnOverride) {
    buttonPressed = true;
    Serial.println("[Firestore/cmd] Button simulated by Firestore");
  }

  // ── 3. Command dispatch ────────────────────────────────────────────────
  if (command == "buzz") {
    buzzerBeepAsync(3, 200);
    Serial.println("[Firestore/cmd] Beep triggered");

  } else if (command == "display") {
    if (displayText.length() > 0) {
      screenPrint(6, displayText);
      Serial.println("[Firestore/cmd] Display: " + displayText);
    }

  } else if (command == "send_sms") {
    // Send SMS using command-specific fields (independent of sms_send flag)
    if (smsNumber.length() > 0 && smsMessage.length() > 0) {
      Serial.println("[Firestore/cmd] SMS via 'send_sms' command");
      sendSMS(smsNumber, smsMessage);
    } else {
      Serial.println("[Firestore/cmd] send_sms: missing number or message");
    }

  } else if (command == "gps_sms") {
    sendLocationSMS();

  }
  // "idle" and any unknown command → no action

  // ── 4. sms_send flag — separate trigger mechanism ─────────────────────
  // Sends once when sms_send transitions to true; ignored until reset to false.
  if (smsSend && !smsSentFlag) {
    if (smsNumber.length() > 0 && smsMessage.length() > 0) {
      Serial.println("[Firestore/cmd] SMS triggered by sms_send flag");
      sendSMS(smsNumber, smsMessage);
      smsSentFlag = true;   // block re-send until Firestore resets sms_send to false
    } else {
      Serial.println("[Firestore/cmd] sms_send=true but number/message missing");
    }
  }
  if (!smsSend) {
    smsSentFlag = false;  // Firestore cleared the flag — ready for next trigger
  }
}

// ==========================================================================
// =====================  MODEM INIT  =======================================
// ==========================================================================

/**
 * modemInit()
 * Powers on and initialises the A7608 modem.
 * Contains blocking delays — acceptable as this runs only once in setup().
 */
void modemInit() {
  Serial.println("[Modem] Powering on...");

  pinMode(MODEM_POWERON, OUTPUT); digitalWrite(MODEM_POWERON, HIGH);
  pinMode(MODEM_PWRKEY,  OUTPUT);
  digitalWrite(MODEM_PWRKEY, LOW);  delay(100);
  digitalWrite(MODEM_PWRKEY, HIGH); delay(1000);
  digitalWrite(MODEM_PWRKEY, LOW);
  delay(10000);  // wait for modem boot

  modemSerial.begin(115200, SERIAL_8N1, MODEM_RX, MODEM_TX);
  gpsSerial.begin(9600,    SERIAL_8N1, GPS_RX,   GPS_TX);

  if (sendAT("AT",      3000).indexOf("OK")    != -1) Serial.println("[Modem] AT      OK");
  else { Serial.println("[Modem] NOT responding!"); return; }

  if (sendAT("AT+CPIN?", 3000).indexOf("READY") != -1) Serial.println("[Modem] SIM     OK");
  else { Serial.println("[Modem] SIM not ready!"); return; }

  String reg = sendAT("AT+CREG?", 3000);
  if (reg.indexOf("0,1") != -1 || reg.indexOf("0,5") != -1)
    Serial.println("[Modem] Network OK");
  else
    Serial.println("[Modem] Network NOT registered yet");

  // SMS config
  sendAT("AT+CMGF=1",          3000);  delay(200);
  sendAT("AT+CSCS=\"GSM\"",    2000);  delay(200);
  sendAT("ATE0",               2000);  delay(200);  // disable echo
  sendAT("AT+CSMP=17,167,0,0", 2000);  delay(200);

  // GPS power on
  sendAT("AT+CGNSSPWR=0", 2000); delay(500);
  sendAT("AT+CGNSSPWR=1", 3000); delay(1000);
  sendAT("AT+CGNSAID=31,1,1", 2000); delay(200);  // enable A-GPS

  String pwrCheck = sendAT("AT+CGNSSPWR?", 2000);
  if (pwrCheck.indexOf("1") != -1) Serial.println("[GPS] Powered on");
  else                               Serial.println("[GPS] WARNING — check power");

  Serial.println("[Modem] Init complete. GPS searching...");
}

// ==========================================================================
// =====================  SETUP  ============================================
// ==========================================================================

void setup() {
  Serial.begin(115200);

  // GPIO
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, BUZZER_OFF);
  attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), handleButtonInterrupt, FALLING);

  EEPROM.begin(EEPROM_SIZE);

  // Display
  screenInit();
  screenLoading();

  // WiFi AP
  startAPMode();
  screenShowAPMode();

  // Web server routes
  server.on("/",              handleRoot);
  server.on("/connect",       handleConnect);
  server.on("/disconnect",    handleDisconnect);
  server.on("/status",        handleStatus);
  server.on("/rpi_connected", handleRpiConnected);
  server.begin();

  // Modem + GPS
  modemInit();

  // Firestore command/control init
  firestoreSetup();

  Serial.println("ESP_READY");
  serialReport();

  // Restore saved WiFi (if any)
  String ssid, pass;
  if (readWiFi(ssid, pass)) {
    pendingSSID      = ssid;
    pendingPass      = pass;
    connectRequested = true;
  } else {
    wifiState = WiFiState::AP_ONLY;
  }
}

// ==========================================================================
// =====================  LOOP  =============================================
// ==========================================================================

void loop() {
  // ── Web server ───────────────────────────────────────────────────────────
  server.handleClient();

  // ── WiFi state machine ───────────────────────────────────────────────────
  wifiStateMachineUpdate();

  // ── Non-blocking buzzer / alarm ──────────────────────────────────────────
  buzzerUpdate();
  alarmUpdate();

  // ── GPS (NMEA + AT poll) ─────────────────────────────────────────────────
  gpsUpdate();

  // ── Modem unsolicited message drain ──────────────────────────────────────
  modemUnsolicitedUpdate();

  // ── Firestore: caregiver phone list ─────────────────────────────────────
  phoneFetchUpdate();

  // ── Firestore: command / control document ────────────────────────────────
  firestoreCmdSync();

  // ── Serial commands from Raspberry Pi ───────────────────────────────────
  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();

    if      (cmd == "BUZZER_ON")  { alarmState = true;  digitalWrite(BUZZER_PIN, BUZZER_ON); }
    else if (cmd == "BUZZER_OFF") { alarmState = false; digitalWrite(BUZZER_PIN, BUZZER_OFF); }
    else if (cmd == "ALARM_ON")   { alarmState = true; }
    else if (cmd == "ALARM_OFF")  { alarmState = false; digitalWrite(BUZZER_PIN, BUZZER_OFF); }
    else if (cmd == "STATUS")          { serialReport(); }
    else if (cmd == "GET_WIFI_STATUS") { serialReport(); sendCredentialsToRpi(); }
    else if (cmd == "GPS_STATUS")      {
      Serial.println("[GPS] Fixed: " + String(gpsFixed ? "YES" : "NO"));
      if (gpsFixed) {
        Serial.printf("      LAT: %.6f  LON: %.6f\n", (float)gpsLat, (float)gpsLon);
        Serial.printf("      Link: https://maps.google.com/?q=%.6f,%.6f\n", (float)gpsLat, (float)gpsLon);
      }
    }
    else if (cmd == "GPS_SMS")    { sendLocationSMS(); }
    else if (cmd.startsWith("SMS:")) {
      // Format: SMS:+201XXXXXXXXX:message body
      int firstColon = cmd.indexOf(':', 4);
      if (firstColon != -1) {
        String num = cmd.substring(4, firstColon);
        String msg = cmd.substring(firstColon + 1);
        sendSMS(num, msg);
      }
    }
    else if (cmd == "RPI_CONNECTED") {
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

  // ── Physical button (ISR-flagged) ────────────────────────────────────────
  if (buttonPressed) {
    buttonPressed = false;
    screenPrint(4, "BTN Pressed");
    buzzerBeepAsync(1, 150);
    Serial.println("BTN_PRESS");
    // Optional: automatically send GPS location on button press
    // sendLocationSMS();
  }

  // ── Periodic serial status report ────────────────────────────────────────
  if (millis() - lastSerialStatus > SERIAL_STATUS_INTERVAL_MS) {
    lastSerialStatus = millis();
    serialReport();
  }
}
