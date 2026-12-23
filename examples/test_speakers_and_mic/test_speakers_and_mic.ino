/*
  Improved Test: MAX9814 Microphone + PAM8406 Speaker Amplifier
  ESP32 - Mic on ADC GPIO34, Speaker DAC on GPIO25

  Fixes:
  - DC offset removal
  - Low-pass filtering
  - Higher sample rate
  - Cleaner DAC scaling
*/

#include "driver/dac.h"
#include <math.h>

// --- Pins ---
#define MIC_PIN       34
#define SPEAKER_DAC   DAC_CHANNEL_1  // GPIO25

// --- Audio ---
#define SAMPLE_RATE   12500   // improved from 8kHz
#define TONE_FREQ     1000

// --- Filter ---
float filtered = 0;
const float alpha = 0.15;   // smoothing factor (0–1)

// ================= SETUP =================
void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println("=== Improved PAM8406 + MAX9814 Test ===");

  // ADC config
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  // DAC enable
  dac_output_enable(SPEAKER_DAC);

  Serial.println("Commands:");
  Serial.println("  t = Play tone");
  Serial.println("  m = Read mic");
  Serial.println("  p = Mic passthrough");
}

// ================= TONE =================
void playTone(int freq, int durationMs) {
  Serial.printf("Playing %dHz tone...\n", freq);

  float phase = 0;
  float step = 2.0f * M_PI * freq / SAMPLE_RATE;
  unsigned long end = millis() + durationMs;

  while (millis() < end) {
    uint8_t sample = (uint8_t)(127.5f + 127.5f * sin(phase));
    dac_output_voltage(SPEAKER_DAC, sample);

    phase += step;
    if (phase >= 2.0f * M_PI) phase -= 2.0f * M_PI;

    delayMicroseconds(1000000 / SAMPLE_RATE);
  }

  dac_output_voltage(SPEAKER_DAC, 128);
  Serial.println("Done.");
}

// ================= MIC READ =================
void readMic(int durationMs) {
  Serial.println("Reading mic...");
  unsigned long end = millis() + durationMs;

  int maxVal = -2048;
  int minVal = 2048;

  while (millis() < end) {
    int raw = analogRead(MIC_PIN) - 2048;

    if (raw > maxVal) maxVal = raw;
    if (raw < minVal) minVal = raw;

    Serial.printf("MIC: %5d |", raw);

    int bar = map(raw, -2048, 2047, 0, 40);
    for (int i = 0; i < bar; i++) Serial.print("#");

    Serial.println();
    delay(50);
  }

  Serial.printf("Range: %d to %d\n", minVal, maxVal);
}

// ================= PASSTHROUGH =================
void micPassthrough(int durationMs) {
  Serial.println("Mic → Speaker passthrough...");

  unsigned long end = millis() + durationMs;

  while (millis() < end) {
    // --- Read and center signal ---
    int raw = analogRead(MIC_PIN) - 2048;

    // --- Low-pass filter ---
    filtered = alpha * raw + (1.0f - alpha) * filtered;

    // --- Back to DAC range ---
    int shifted = (int)(filtered + 2048);

    // Clamp
    if (shifted < 0) shifted = 0;
    if (shifted > 4095) shifted = 4095;

    // Convert 12-bit → 8-bit
    uint8_t dacVal = shifted >> 4;

    dac_output_voltage(SPEAKER_DAC, dacVal);

    // ~12.5 kHz sampling
    delayMicroseconds(1000000 / SAMPLE_RATE);
  }

  dac_output_voltage(SPEAKER_DAC, 128);
  Serial.println("Done.");
}

// ================= LOOP =================
void loop() {
  if (Serial.available()) {
    char cmd = Serial.read();

    if (cmd == 't') playTone(TONE_FREQ, 5000);
    else if (cmd == 'm') readMic(3000);
    else if (cmd == 'p') micPassthrough(15000);
  }
}
