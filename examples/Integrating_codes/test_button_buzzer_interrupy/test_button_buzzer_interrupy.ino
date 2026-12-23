#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

// ===== Pins =====
#define BUTTON_PIN  32
#define BUZZER_PIN  19

// ===== Screen config =====
#define TOTAL_LINES 6
#define FONT_USED   4   // Largest safe font for 6 lines
#define LINE_HEIGHT 40  // Adjust based on your display

// ===== Interrupt flag =====
volatile bool buttonPressed = false;

// ===== ISR =====
void IRAM_ATTR handleButtonInterrupt() {
  buttonPressed = true;
}

// ======================================================
// ================= SCREEN FUNCTIONS ====================
// ======================================================

// Initialize screen
void screenInit() {
  tft.init();
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);
  tft.setTextFont(FONT_USED);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
}

// Get Y position of line
int getLineY(uint8_t line) {
  return line * LINE_HEIGHT;
}

// Print text on specific line
void screenPrint(uint8_t line, const char* text) {
  if (line >= TOTAL_LINES) return;

  int y = getLineY(line);

  // Clear that line first
  tft.fillRect(0, y, tft.width(), LINE_HEIGHT, TFT_BLACK);

  tft.setCursor(0, y);
  tft.print(text);
}

// Clear specific line
void screenClearLine(uint8_t line) {
  if (line >= TOTAL_LINES) return;

  int y = getLineY(line);
  tft.fillRect(0, y, tft.width(), LINE_HEIGHT, TFT_BLACK);
}

// Clear entire screen
void screenClearAll() {
  tft.fillScreen(TFT_BLACK);
}

// Center text helper
void screenPrintCenter(const char* text) {
  tft.setTextDatum(MC_DATUM); // Middle Center

  int centerX = tft.width() / 2;
  int centerY = tft.height() / 2;

  tft.drawString(text, centerX, centerY);

  // Restore default (important so other prints behave normally)
  tft.setTextDatum(TL_DATUM);
}

// Loading screen
void screenLoading() {
  screenClearAll();

  tft.setTextFont(4);  // ensure correct font
  screenPrint(2, "                  AYN");
  screenPrint(3, "Loading");
  tft.setCursor(100, 120);
  for(int l_count=0; l_count < 10; l_count++){
    tft.print(".");
    delay(200);
  }
}

// ======================================================
// ================== BUZZER FUNCTION ====================
// ======================================================

void buzzerBeep(uint8_t numbeeps, uint16_t durationMs) {
  for(int l_num = numbeeps; l_num > 0; l_num-- ){
    digitalWrite(BUZZER_PIN, LOW);   // ON
    delay(durationMs);
    digitalWrite(BUZZER_PIN, HIGH);  // OFF
    delay(durationMs);
  }
}

// ======================================================
// ======================= SETUP =========================
// ======================================================

void setup() {
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);

  digitalWrite(BUZZER_PIN, HIGH); // OFF

  attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), handleButtonInterrupt, FALLING);

  screenInit();

  // Show loading
  screenLoading();

  buzzerBeep(5, 200);

  // Example usage
  screenClearAll();
  screenPrint(0, "Line 0");
  screenPrint(1, "Line 1");
  screenPrint(2, "Line 2");
  screenPrint(3, "Line 3");
  screenPrint(4, "Line 4");
  screenPrint(5, "Line 5");
}

// ======================================================
// ======================== LOOP =========================
// ======================================================

void loop() {

  if (buttonPressed) {
    screenPrint(2, "Button Pressed!");

    buzzerBeep(1, 200);

    buttonPressed = false;
  }
}
