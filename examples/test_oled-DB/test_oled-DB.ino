#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <TFT_eSPI.h>

// ================= WIFI =================
#define WIFI_SSID "REPLACE_WITH_WIFI_SSID"
#define WIFI_PASSWORD "REPLACE_WITH_WIFI_PASSWORD"

// ================= FIREBASE =================
#define API_KEY "REPLACE_WITH_API_KEY"
#define DATABASE_URL "REPLACE_WITH_DATABASE_URL"
#define USER_EMAIL "REPLACE_WITH_USER_EMAIL"
#define USER_PASSWORD "REPLACE_WITH_USER_PASSWORD"

// ===== FIREBASE OBJECTS =====
FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// ===== TFT =====
TFT_eSPI tft = TFT_eSPI();

// ===== Screen settings =====
#define SCREEN_W 240
#define SCREEN_H 240
#define LINE_H 24
#define MAX_LINES (SCREEN_H / LINE_H)

// ===== UI FUNCTIONS =====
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

// ===== SETUP =====
void setup() {
  Serial.begin(115200);

  // TFT init
  tft.init();
  tft.setRotation(0);
  clearScreen();

  drawLine(4, "Booting...");

  // WiFi
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  drawLine(5, "Connecting WiFi");

  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
  }

  drawLine(5, "WiFi OK");

  // Firebase config
  config.api_key = API_KEY;
  config.database_url = DATABASE_URL;

  auth.user.email = USER_EMAIL;
  auth.user.password = USER_PASSWORD;

  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  // Fix SSL issue
  fbdo.setBSSLBufferSize(4096, 1024);

  drawLine(6, "Firebase Ready");
}

// ===== LOOP =====
void loop() {

  if (Firebase.ready()) {

    // Read message
    if (Firebase.RTDB.getString(&fbdo, "/device/message")) {
      String msg = fbdo.stringData();
      drawLine(0, "Msg: " + msg);
    } else {
      drawLine(0, "Msg ERR");
      Serial.println(fbdo.errorReason());
    }

    // Read value
    if (Firebase.RTDB.getInt(&fbdo, "/device/value")) {
      int val = fbdo.intData();
      drawLine(1, "Val: " + String(val));
    } else {
      drawLine(1, "Val ERR");
    }

    // Status line
    drawLine(9, "Updated...");
  }

  delay(1);
}
