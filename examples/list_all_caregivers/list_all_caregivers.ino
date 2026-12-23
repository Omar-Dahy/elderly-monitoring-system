#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>

// ================= WIFI =================
#define WIFI_SSID "REPLACE_WITH_WIFI_SSID"
#define WIFI_PASSWORD "REPLACE_WITH_WIFI_PASSWORD"

// ===== FIRESTORE =====
#define FIRESTORE_URL "https://firestore.googleapis.com/v1/projects/YOUR_PROJECT_ID/databases/(default)/documents/caregivers"

// ================= TFT =================
TFT_eSPI tft = TFT_eSPI();

// ================= SCREEN =================
#define SCREEN_W 240
#define SCREEN_H 240
#define LINE_H 24
#define MAX_LINES (SCREEN_H / LINE_H)

// ================= STATE =================
String lastPhone = "";
String phone = "";

// ================= UI =================
void drawLine(int line, String text) {
  if (line < 0 || line >= MAX_LINES) return;

  int y = line * LINE_H;

  tft.fillRect(0, y, SCREEN_W, LINE_H, TFT_BLACK);
  tft.setTextFont(4);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setCursor(0, y);
  tft.print(text);
}

void displayPhone(String l_phone) {
  if (l_phone != lastPhone) {
    drawLine(0, "Caregiver:");
    drawLine(1, l_phone);
    lastPhone = l_phone;
  }
}

// ================= NETWORK =================
bool fetchFirestore(String &payload) {
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient https;
  https.setReuse(false);

  if (!https.begin(client, FIRESTORE_URL)) return false;

  int httpCode = https.GET();

  if (httpCode != 200) {
    Serial.println("HTTP Code: " + String(httpCode));
    Serial.println(https.getString());
    https.end();
    return false;
  }

  payload = https.getString();
  https.end();
  return true;
}

// ================= PARSER =================
String parseField(DynamicJsonDocument &doc, const char* fieldName) {

  if (!doc["fields"].containsKey(fieldName))
    return "N/A";

  JsonObject field = doc["fields"][fieldName];

  if (field.containsKey("stringValue"))
    return field["stringValue"].as<String>();

  if (field.containsKey("integerValue"))
    return field["integerValue"].as<String>();

  return "N/A";
}

// ================= TASK =================
void updateTask() {

  String payload;

  if (!fetchFirestore(payload)) {
    drawLine(0, "HTTP/WiFi ERR");
    return;
  }

  DynamicJsonDocument doc(4096); // bigger for list
  if (deserializeJson(doc, payload)) {
    drawLine(0, "JSON ERR");
    return;
  }

  displayCaregivers(doc);
}

// ================= Display Caregivers =================
void displayCaregivers(DynamicJsonDocument &doc) {

  if (!doc.containsKey("documents")) {
    drawLine(0, "No data");
    return;
  }

  JsonArray docs = doc["documents"].as<JsonArray>();

  drawLine(0, "Caregivers:");

  int line = 1;

  for (JsonObject d : docs) {

    if (line >= MAX_LINES) break;

    String phone = "N/A";

    JsonObject fields = d["fields"];

    if (fields.containsKey("phoneNumber")) {

      JsonObject p = fields["phoneNumber"];

      if (p.containsKey("stringValue"))
        phone = p["stringValue"].as<String>();
      else if (p.containsKey("integerValue"))
        phone = p["integerValue"].as<String>();
    }

    drawLine(line, phone);
    line++;
  }
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  tft.init();
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);

  drawLine(7, "Booting...");

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
  }

  drawLine(8, "WiFi OK");
}

// ================= LOOP =================
void loop() {
  static unsigned long lastRun = 0;

  if (millis() - lastRun > 3000) {
    updateTask();
    lastRun = millis();
  }
}
