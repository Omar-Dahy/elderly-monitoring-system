/*
 * LILYGO T-A7608SA-H - SMS Sender + GPS Tracker
 * - Auto-polls GPS in loop from startup
 * - Notifies Serial when fix found, then STOPS polling
 * - Type: GPS       → sends location SMS to GPS_TARGET
 * - Type: SEND:01XXXXXXXXX:message → send SMS
 * - Type: READ      → read unread SMS
 * - Type: STATUS    → network info
 * - Type: GPSSTATUS → GPS debug info
 * Egypt code +20 added automatically
 */

#include <HardwareSerial.h>

#define MODEM_RX      27
#define MODEM_TX      26
#define MODEM_PWRKEY  4
#define MODEM_POWERON 12

#define GPS_RX        34
#define GPS_TX        33

HardwareSerial modemSerial(1);
HardwareSerial gpsSerial(2);

String modemBuffer = "";
String gpsBuffer   = "";

volatile float  gpsLat      = 0;
volatile float  gpsLon      = 0;
volatile bool   gpsFixed    = false;
unsigned long   gpsFixTime  = 0;

// GPS polling
unsigned long lastGpsPoll  = 0;
#define GPS_POLL_INTERVAL   3000
int gpsPollAttempt = 0;

#define GPS_TARGET "REPLACE_WITH_GPS_TARGET"  // without leading 0, +20 prepended below

// ─────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(12000);

  pinMode(MODEM_POWERON, OUTPUT); digitalWrite(MODEM_POWERON, HIGH);
  pinMode(MODEM_PWRKEY,  OUTPUT);
  digitalWrite(MODEM_PWRKEY, LOW);  delay(100);
  digitalWrite(MODEM_PWRKEY, HIGH); delay(1000);
  digitalWrite(MODEM_PWRKEY, LOW);
  delay(10000);

  modemSerial.begin(115200, SERIAL_8N1, MODEM_RX, MODEM_TX);
  gpsSerial.begin(9600,    SERIAL_8N1, GPS_RX,   GPS_TX);

  Serial.println("\n========================================");
  Serial.println("   LILYGO T-A7608SA-H - GPS Tracker");
  Serial.println("========================================");
  Serial.println("Commands:");
  Serial.println("  GPS                   → send location SMS");
  Serial.println("  SEND:01XXXXXXXXX:msg  → send SMS");
  Serial.println("  READ                  → read SMS inbox");
  Serial.println("  STATUS                → network info");
  Serial.println("  GPSSTATUS             → GPS debug");
  Serial.println("========================================\n");

  if (sendAT("AT", 3000).indexOf("OK") != -1)
    Serial.println("Modem    OK");
  else { Serial.println("Modem not responding!"); return; }

  if (sendAT("AT+CPIN?", 3000).indexOf("READY") != -1)
    Serial.println("SIM      OK");
  else { Serial.println("SIM not ready!"); return; }

  String reg = sendAT("AT+CREG?", 3000);
  if (reg.indexOf("0,1") != -1 || reg.indexOf("0,5") != -1)
    Serial.println("Network  OK");
  else
    Serial.println("Network  Not registered yet...");

  // ✅ SMS Configuration - محسّنة
  sendAT("AT+CMGF=1", 3000);        // Text mode
  delay(200);
  sendAT("AT+CSCS=\"GSM\"", 2000);  // GSM character set
  delay(200);

  // ✅ إضافة: تأكيد الإعدادات
  String charset = sendAT("AT+CSCS?", 2000);
  if (charset.indexOf("GSM") != -1) {
    Serial.println("SMS Mode OK (GSM encoding)");
  } else {
    Serial.println("SMS Mode OK (encoding: " + charset + ")");
  }

  // ✅ إضافة: تعطيل Echo عشان ميأثرش على الـ responses
  sendAT("ATE0", 2000);
  delay(200);

  // GPS power on
  sendAT("AT+CGNSSPWR=0", 2000);
  delay(500);
  sendAT("AT+CGNSSPWR=1", 3000);
  delay(1000);
  String pwrCheck = sendAT("AT+CGNSSPWR?", 2000);
  if (pwrCheck.indexOf("1") != -1)
    Serial.println("GPS      OK - Powered on");
  else
    Serial.println("GPS      WARNING - Check power");

  // ✅ إضافة: تحسين استقبال GPS
  sendAT("AT+CGNSAID=31,1,1", 2000);  // Enable A-GPS
  delay(200);

  // ✅ Optional: SMS Service Center (بيختلف حسب الشبكة)
  sendAT("AT+CSCA?", 2000);  // عرض الـ service center الحالي
  delay(200);

  // ✅ Optional: SMS Parameters
  sendAT("AT+CSMP=17,167,0,0", 2000);  // Default SMS parameters
  delay(200);

  Serial.println("\nSearching for GPS fix... (go outdoors for best results)");
  Serial.println("You can use all commands while waiting.\n");
}
// ─────────────────────────────────────────────
void loop() {

  // ── 1. GPS polling — stops COMPLETELY once fixed ──
  if (!gpsFixed) {
    if (millis() - lastGpsPoll >= GPS_POLL_INTERVAL) {
      lastGpsPoll = millis();
      pollGPSOnce();
    }
  }

  // ── 2. NMEA from hardware GPS UART ───────────
  while (gpsSerial.available()) {
    char c = gpsSerial.read();
    if (c == '\n') {
      parseNMEA(gpsBuffer);
      gpsBuffer = "";
    } else {
      gpsBuffer += c;
    }
  }

  // ── 3. Modem unsolicited messages ────────────
  while (modemSerial.available()) {
    char c = modemSerial.read();
    modemBuffer += c;
  }
  if (modemBuffer.indexOf("+CMTI") != -1) {
    Serial.println("[!] New SMS received! Type READ to view.");
    modemBuffer = "";
  } else if (modemBuffer.indexOf("+CRING") != -1) {
    Serial.println("[!] Incoming call!");
    modemBuffer = "";
  }
  if (modemBuffer.length() > 200) modemBuffer = "";

  // ── 4. Serial commands ────────────────────────
  if (Serial.available()) {
    String input = Serial.readStringUntil('\n');
    input.trim();

    if (input.startsWith("SEND:")) {
      int firstColon = input.indexOf(':', 5);
      if (firstColon == -1) {
        Serial.println("Wrong format! Use: SEND:01XXXXXXXXX:message");
        return;
      }
      String number  = input.substring(5, firstColon);
      String message = input.substring(firstColon + 1);
      if (number.startsWith("01") && number.length() == 11)
        number = "+2" + number;
      Serial.println("Sending to: " + number);
      sendSMS(number, message);

    } else if (input == "GPS") {
      sendLocationSMS();
      //
    } else if (input == "GPSSTATUS") {
      printGPSStatus();

    } else if (input == "READ") {
      readSMS();

    } else if (input == "STATUS") {
      checkStatus();

    } else if (input.startsWith("AT")) {
      Serial.println(sendAT(input, 3000));

    } else if (input == "TEST") {
      // Use same number format as SEND: command (confirmed working)
      String number = "REPLACE_WITH_PHONE_NUMBER";
      number = "+966" + number;   // → +20XXXXXXXXXX
      sendSMS(number, "SOS: maps.google.com/?q=COORDINATE_PLACEHOLDER,COORDINATE_PLACEHOLDER" );

      //Serial.println(sendAT("AT+CMGF?", 2000));
      //Serial.println(sendAT("AT+CSCA?", 2000));
      //Serial.println(sendAT("AT+CREG?", 2000));
      //Serial.println(sendAT("AT+CSQ",   2000));
    } else if (input.length() > 0) {
      Serial.println("Unknown command. Commands: GPS | SEND:01X:msg | READ | STATUS | GPSSTATUS");
    }
  }
}

// ─────────────────────────────────────────────
// Parses +CGNSSINFO response — handles all known field layouts
// Real response example:
//   fields:      0  1  2   3  4    5   6     7      8 ...
bool parseCGNSSINFO(String info, float &outLat, float &outLon) {
  int dataStart = info.indexOf("+CGNSSINFO:") + 11;
  if (dataStart < 11) return false;

  String data = info.substring(dataStart);
  data.trim();

  // Split into fields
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

  // Try all known layouts by scanning for a valid (lat, dir, lon, dir) pattern
  // Valid lat field: numeric, >= 4 chars, value > 0
  // Valid dir field: single char N/S or E/W
  for (int i = 0; i <= fieldCount - 4; i++) {
    float rawLat = fields[i].toFloat();
    if (rawLat <= 0 || fields[i].length() < 4) continue;

    char latDir = (fields[i+1].length() > 0) ? fields[i+1].charAt(0) : 0;
    if (latDir != 'N' && latDir != 'S') continue;

    float rawLon = fields[i+2].toFloat();
    if (rawLon <= 0 || fields[i+2].length() < 4) continue;

    char lonDir = (fields[i+3].length() > 0) ? fields[i+3].charAt(0) : 0;
    if (lonDir != 'E' && lonDir != 'W') continue;

    // AT+CGNSSINFO already returns decimal degrees — use directly
    float newLat = rawLat;
    float newLon = rawLon;
    if (latDir == 'S') newLat = -newLat;
    if (lonDir == 'W') newLon = -newLon;

    if (newLat == 0.0 && newLon == 0.0) continue;

    outLat = newLat;
    outLon = newLon;
    return true;
  }

  return false;
}

// ─────────────────────────────────────────────
// Single non-blocking GPS poll attempt
void pollGPSOnce() {
  if (gpsFixed) return;   // Guard #1

  gpsPollAttempt++;
  String info = sendAT("AT+CGNSSINFO", 3000);

  if (gpsFixed) return;   // Guard #2: NMEA may have fixed it during sendAT wait

  // Print raw response on first 5 attempts and every 10 thereafter
  if (gpsPollAttempt <= 5 || gpsPollAttempt % 10 == 0) {
    Serial.println("  [GPS poll #" + String(gpsPollAttempt) + "] " + info);
  }

  if (info.indexOf("+CGNSSINFO:") == -1) return;

  float newLat = 0, newLon = 0;
  if (!parseCGNSSINFO(info, newLat, newLon)) return;

  if (gpsFixed) return;   // Guard #3

  // ── Fix acquired! Store and notify ──
  gpsLat     = newLat;
  gpsLon     = newLon;
  gpsFixed   = true;
  gpsFixTime = millis();

  Serial.println();
  Serial.println("╔══════════════════════════════════════════╗");
  Serial.printf( "║  GPS FIX FOUND! (after %d attempts)      \n", gpsPollAttempt);
  Serial.printf( "║  LAT : %.6f                              \n", gpsLat);
  Serial.printf( "║  LON : %.6f                              \n", gpsLon);
  Serial.printf( "║  Link: https://maps.google.com/?q=%.6f,%.6f\n", gpsLat, gpsLon);
  Serial.println("║  GPS polling stopped.                    ");
  Serial.println("║  Type GPS to send location SMS.          ");
  Serial.println("╚══════════════════════════════════════════╝");
  Serial.println();
}

void sendLocationSMS() {
  if (!gpsFixed) {
    Serial.println("No GPS fix yet! Still searching... (" + String(gpsPollAttempt) + " attempts so far)");
    Serial.println("Go outdoors and wait for the fix message, then type GPS again.");
    return;
  }

  String number = "REPLACE_WITH_PHONE_NUMBER";
  number = "+2" + number;

  // ✅ Format coordinates to 6 decimal places
  char latStr[16], lonStr[16];
  dtostrf(gpsLat, 1, 6, latStr);  // min width, 6 decimals
  dtostrf(gpsLon, 1, 6, lonStr);

  String fullurl = "maps.google.com/?q=" + String(latStr) + "," + String(lonStr);

  Serial.println("\n[GPS] Sending location SMS...");
  Serial.println("LAT: " + String(latStr));
  Serial.println("LON: " + String(lonStr));
  Serial.println("URL: " + fullurl);

  sendSMS(number, fullurl);
  delay(3000);
}

// ─────────────────────────────────────────────
void printGPSStatus() {
  Serial.println("\n--- GPS Status ---");
  Serial.println(sendAT("AT+CGNSSPWR?", 2000));
  Serial.println(sendAT("AT+CGNSSINFO", 3000));
  if (gpsFixed) {
    Serial.printf("  Last fix : %.6f, %.6f\n", gpsLat, gpsLon);
    Serial.printf("  Age      : %lu seconds ago\n", (millis() - gpsFixTime) / 1000);
    Serial.printf("  Link     : https://maps.google.com/?q=%.6f,%.6f\n", gpsLat, gpsLon);
    Serial.println("  Polling  : STOPPED (fix acquired)");
  } else {
    Serial.printf("  No fix yet. Attempts: %d\n", gpsPollAttempt);
    Serial.println("  Polling  : ACTIVE");
  }
  Serial.println();
}

// ─────────────────────────────────────────────
void parseNMEA(String sentence) {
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

  // NMEA sentences DO use DDMM.MMMMM format — convert correctly
  int latDeg = (int)(rawLat / 100);
  int lonDeg = (int)(rawLon / 100);
  float newLat = latDeg + (rawLat - latDeg * 100) / 60.0;
  float newLon = lonDeg + (rawLon - lonDeg * 100) / 60.0;
  if (latDir == 'S') newLat = -newLat;
  if (lonDir == 'W') newLon = -newLon;

  if (newLat == 0.0 && newLon == 0.0) return;

  bool wasFixed = gpsFixed;

  gpsLat     = newLat;
  gpsLon     = newLon;
  gpsFixed   = true;
  gpsFixTime = millis();

  if (!wasFixed) {
    Serial.println();
    Serial.println("╔══════════════════════════════════════════╗");
    Serial.println("║  GPS FIX FOUND! (via NMEA)               ");
    Serial.printf( "║  LAT : %.6f                              \n", gpsLat);
    Serial.printf( "║  LON : %.6f                              \n", gpsLon);
    Serial.printf( "║  Link: https://maps.google.com/?q=%.6f,%.6f\n", gpsLat, gpsLon);
    Serial.println("║  GPS polling stopped.                    ");
    Serial.println("║  Type GPS to send location SMS.          ");
    Serial.println("╚══════════════════════════════════════════╝");
    Serial.println();
  }
}

// ─────────────────────────────────────────────
void sendSMS(String number, String message) {
  modemBuffer = "";
  while (modemSerial.available()) modemSerial.read();
  delay(500);

  // ✅ إضافة: تعيين الـ encoding على GSM (بدل UCS2)
  modemSerial.println("AT+CSCS=\"GSM\"");
  delay(500);
  while (modemSerial.available()) modemSerial.read(); // تنظيف الـ response

  modemSerial.print("AT+CMGS=\"" + number + "\"\r");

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
    Serial.println("No '>' prompt from modem! Response: " + resp);
    return;
  }

  delay(500);
  modemSerial.print(message);
  delay(1000);
  modemSerial.write(0x1A);  // Ctrl+Z

  resp = "";
  t = millis();
  while (millis() - t < 20000) {
    while (modemSerial.available()) resp += (char)modemSerial.read();
    if (resp.indexOf("+CMGS:") != -1) {
      Serial.println("SMS Sent OK!");
      delay(500);
      while (modemSerial.available()) modemSerial.read();
      modemBuffer = "";
      return;
    }
    if (resp.indexOf("ERROR") != -1) {
      Serial.println("SMS Failed: " + resp);
      modemBuffer = "";
      return;
    }
    delay(50);
  }
  Serial.println("SMS Timeout. Last response: " + resp);
}

// ─────────────────────────────────────────────
void readSMS() {
  Serial.println("\nReading SMS...");
  sendAT("AT+CMGF=1", 1000);
  delay(200);
  String resp = sendAT("AT+CMGL=\"ALL\"", 8000);
  if (resp.length() < 15 || resp.indexOf("+CMGL:") == -1) {
    Serial.println("No messages found.");
    return;
  }
  Serial.println("--- Messages ---");
  Serial.println(resp);
  Serial.println("--- End ---");
}

// ─────────────────────────────────────────────
void checkStatus() {
  Serial.println("\n--- Network Status ---");
  String csq  = sendAT("AT+CSQ",   2000);
  String creg = sendAT("AT+CREG?", 2000);
  String cops = sendAT("AT+COPS?", 2000);

  int s = csq.indexOf(":") + 2;
  int e = csq.indexOf(",");
  int csqVal = (s > 1 && e > s) ? csq.substring(s, e).toInt() : 0;

  Serial.printf("  Signal:   %d/31 (%s)\n", csqVal,
    csqVal >= 20 ? "Excellent" :
    csqVal >= 15 ? "Good" :
    csqVal >= 10 ? "OK" : "Poor");

  if (creg.indexOf("0,1") != -1)      Serial.println("  Network:  Registered (Home)");
  else if (creg.indexOf("0,5") != -1) Serial.println("  Network:  Registered (Roaming)");
  else                                 Serial.println("  Network:  NOT registered!");

  Serial.println("  Operator: " + cops);
  Serial.println();
}

// ─────────────────────────────────────────────
String sendAT(String cmd, int timeout) {
  while (modemSerial.available()) modemSerial.read();
  modemSerial.println(cmd);
  String response = "";
  unsigned long t = millis();
  while (millis() - t < timeout) {
    while (modemSerial.available()) response += (char)modemSerial.read();
    if (response.indexOf("OK") != -1 || response.indexOf("ERROR") != -1) break;
    delay(5);
  }
  return response;
}
