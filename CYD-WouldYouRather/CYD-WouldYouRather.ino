// CYD-WouldYouRather v1.2 -- Would You Rather for the ESP32-2432S028R
// "Cheap Yellow Display" (2.8" resistive touch), landscape 320x240.
//
// Two built-in decks of 1,000 questions each:
//   * Kids deck (questions.h) -- grade 5 and below: science, nature,
//     reading, kindness, money, jobs, art, music, food, seasons.
//   * Adult deck (adult_questions.h) -- deeper questions, some adult
//     humor. Hidden: tap the question counter ("N / 1000") 20 times to
//     switch decks, 20 more to switch back.
// NO REPEATS: each deck is a shuffled permutation of all 1,000 questions,
// walked in order; every option string is used exactly once per deck.
// Shuffle seed + position are saved in NVS per deck, so your place
// survives power cycles. A question can only repeat after you tap
// SHUFFLE (a fresh permutation) or after all 1,000 have been played.
//
// Controls: tap the TOP or BOTTOM choice to pick it, NEXT = next
// question, BACK = previous, SHUFFLE = reshuffle the deck and start
// over. Touch calibration runs on first boot; press the BOOT button
// (GPIO0) any time during play to recalibrate.
//
// CYD-Launcher: this sketch includes the Launcher return snippet at the
// top of setup() (see the comment there), so when it is launched from
// CYD-Launcher a restart returns to the Launcher. Standalone (flashed
// by USB) the snippet is a no-op. See README.md, "CYD-Launcher".
//
// Build: Arduino IDE, board ESP32 Dev Module, ESP32 core 2.0.17,
// Partition Scheme "Minimal SPIFFS (1.9MB APP with OTA)", TFT_eSPI
// configured with setups/User_Setup_CYD_28R_DualUSB.h.
#include <SPI.h>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <math.h>
#include "questions.h"
#include "adult_questions.h"

struct Settings {
  float cal[6] = {};
  bool calValid = false;
  uint32_t seed = 0;      // kids deck
  uint16_t pos = 0;
  uint32_t seedA = 0;     // adult deck
  uint16_t posA = 0;
  bool adult = false;     // which deck is active
};

#define TFT_BL_PIN 21
#define TOUCH_CLK_PIN 25
#define TOUCH_MOSI_PIN 32
#define TOUCH_MISO_PIN 39
#define TOUCH_CS_PIN 33
#define TOUCH_IRQ_PIN 36
#define BOOT_BTN_PIN 0
#define SCR_W 320
#define SCR_H 240

TFT_eSPI tft = TFT_eSPI();
Preferences prefs;
Settings S;
uint16_t deckOrder[QUESTION_COUNT];
int picked = -1;          // -1 none, 0 = A, 1 = B
bool endScreen = false;
bool pActive = false;
unsigned long pStart = 0;
int pZone = 0;

void saveProgress() {
  prefs.begin("cydwyr", false);
  prefs.putBytes("cal", S.cal, sizeof(S.cal));
  prefs.putBool("calv", S.calValid);
  prefs.putUInt("seed", S.seed);
  prefs.putUShort("pos", S.pos);
  prefs.putUInt("seedA", S.seedA);
  prefs.putUShort("posA", S.posA);
  prefs.putBool("adult", S.adult);
  prefs.end();
}
void loadSettings() {
  prefs.begin("cydwyr", true);
  prefs.getBytes("cal", S.cal, sizeof(S.cal));
  S.calValid = prefs.getBool("calv", false);
  S.seed = prefs.getUInt("seed", 0);
  S.pos = prefs.getUShort("pos", 0);
  S.seedA = prefs.getUInt("seedA", 0);
  S.posA = prefs.getUShort("posA", 0);
  S.adult = prefs.getBool("adult", false);
  prefs.end();
  if (S.pos >= QUESTION_COUNT) S.pos = 0;
  if (S.posA >= ADULT_QUESTION_COUNT) S.posA = 0;
}

// --- active-deck accessors (both decks hold exactly 1000) ---
uint32_t& curSeed() { return S.adult ? S.seedA : S.seed; }
uint16_t& curPos() { return S.adult ? S.posA : S.pos; }
int curCount() { return S.adult ? ADULT_QUESTION_COUNT : QUESTION_COUNT; }
const char* qA(int i) { return S.adult ? QA_ADULT[i] : QA[i]; }
const char* qB(int i) { return S.adult ? QB_ADULT[i] : QB[i]; }

uint16_t C565(uint8_t r, uint8_t g, uint8_t b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }
uint16_t colBg() { return C565(18,22,38); }
uint16_t colHeader() { return C565(30,36,54); }
uint16_t colA() { return C565(38,92,160); }
uint16_t colB() { return C565(196,110,28); }
uint16_t colPicked() { return C565(38,160,84); }
uint16_t colMuted() { return C565(170,180,214); }
uint16_t colBtn() { return C565(57,65,94); }

void initBacklight() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(TFT_BL_PIN, 5000, 8);
#else
  ledcSetup(0, 5000, 8); ledcAttachPin(TFT_BL_PIN, 0);
#endif
  ledcWrite(0, 255);
}

// --- deterministic shuffle (xorshift32 + Fisher-Yates) ---
uint32_t rngState = 1;
uint32_t rngNext() { rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5; return rngState; }
void buildDeck() {
  int n = curCount();
  for (int i = 0; i < n; i++) deckOrder[i] = (uint16_t)i;
  rngState = curSeed() ? curSeed() : 12345;
  for (int i = n - 1; i > 0; i--) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    uint16_t t = deckOrder[i]; deckOrder[i] = deckOrder[j]; deckOrder[j] = t;
  }
}
void doShuffle() {
  curSeed() = esp_random();
  if (curSeed() == 0) curSeed() = 987654321;
  curPos() = 0; picked = -1; endScreen = false;
  buildDeck(); saveProgress();
}

// --- touch: bit-bang XPT2046 (proven CYD pattern) ---
inline void touchBegin() { digitalWrite(TOUCH_CS_PIN, LOW); delayMicroseconds(2); }
inline void touchEnd() { digitalWrite(TOUCH_CS_PIN, HIGH); }
uint16_t touchReadChannel(uint8_t cmd) {
  for (int i = 7; i >= 0; i--) { digitalWrite(TOUCH_MOSI_PIN, (cmd >> i) & 1); digitalWrite(TOUCH_CLK_PIN, HIGH); delayMicroseconds(1); digitalWrite(TOUCH_CLK_PIN, LOW); delayMicroseconds(1); }
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) { digitalWrite(TOUCH_CLK_PIN, HIGH); delayMicroseconds(1); v = (uint16_t)((v << 1) | (digitalRead(TOUCH_MISO_PIN) ? 1 : 0)); digitalWrite(TOUCH_CLK_PIN, LOW); delayMicroseconds(1); }
  return (v >> 3) & 0x0FFF;
}
int touchPressureZ() { touchBegin(); uint16_t z1 = touchReadChannel(0xB0); uint16_t z2 = touchReadChannel(0xC0); touchEnd(); return (int)z1 + 4095 - (int)z2; }
bool touchRawSample(uint16_t &rx, uint16_t &ry) {
  touchBegin(); uint16_t z1 = touchReadChannel(0xB0); uint16_t z2 = touchReadChannel(0xC0);
  int z = (int)z1 + 4095 - (int)z2;
  if (z < 350) { touchEnd(); return false; }
  rx = touchReadChannel(0xD0); ry = touchReadChannel(0x90); touchReadChannel(0x90); touchEnd();
  return rx > 100 && rx < 4000 && ry > 100 && ry < 4000;
}
bool touchRawMedian(uint16_t &rx, uint16_t &ry) {
  uint16_t xs[5], ys[5]; int got = 0;
  for (int i = 0; i < 12 && got < 5; i++) { uint16_t x, y; if (touchRawSample(x, y)) { xs[got] = x; ys[got] = y; got++; } delay(2); }
  if (got < 3) return false;
  for (int i = 0; i < got - 1; i++) for (int j = i + 1; j < got; j++) { if (xs[j] < xs[i]) { uint16_t t = xs[i]; xs[i] = xs[j]; xs[j] = t; } if (ys[j] < ys[i]) { uint16_t t = ys[i]; ys[i] = ys[j]; ys[j] = t; } }
  rx = xs[got / 2]; ry = ys[got / 2]; return true;
}
bool touchPressed() { if (digitalRead(TOUCH_IRQ_PIN) == LOW) return true; return touchPressureZ() > 350; }
bool readTouch(int &sx, int &sy) {
  if (!S.calValid) return false;
  if (!touchPressed()) return false;
  uint16_t rx, ry; if (!touchRawMedian(rx, ry)) return false;
  const float* c = S.cal;
  sx = constrain((int)lroundf(c[0] * rx + c[1] * ry + c[2]), 0, tft.width() - 1);
  sy = constrain((int)lroundf(c[3] * rx + c[4] * ry + c[5]), 0, tft.height() - 1);
  return true;
}
bool solveAxis(const float r[3][2], const float s[3], float out[3]) {
  float det = r[0][0] * (r[1][1] - r[2][1]) - r[0][1] * (r[1][0] - r[2][0]) + (r[1][0] * r[2][1] - r[2][0] * r[1][1]);
  if (fabsf(det) < 1.0f) return false;
  out[0] = (s[0] * (r[1][1] - r[2][1]) - r[0][1] * (s[1] - s[2]) + (s[1] * r[2][1] - s[2] * r[1][1])) / det;
  out[1] = (r[0][0] * (s[1] - s[2]) - s[0] * (r[1][0] - r[2][0]) + (s[2] * r[1][0] - s[1] * r[2][0])) / det;
  out[2] = (r[0][0] * (r[1][1] * s[2] - r[2][1] * s[1]) - r[0][1] * (r[1][0] * s[2] - r[2][0] * s[1]) + s[0] * (r[1][0] * r[2][1] - r[2][0] * r[1][1])) / det;
  return true;
}
void runCalibration() {
  const int W = tft.width(), H = tft.height(), M = 24;
  const int cornerX[4] = {M, W - M, M, W - M};
  const int cornerY[4] = {M, M, H - M, H - M};
  float rawPts[4][2];
  for (int c = 0; c < 4; c++) {
    tft.fillScreen(colBg()); tft.setTextColor(TFT_WHITE, colBg()); tft.setFreeFont(&FreeSansBold12pt7b);
    tft.setCursor((W - tft.textWidth("Touch calibration")) / 2, H / 2 - 24); tft.print("Touch calibration");
    tft.setFreeFont(&FreeSans9pt7b);
    String line = "Tap the + marker, corner " + String(c + 1) + " of 4";
    tft.setCursor((W - tft.textWidth(line)) / 2, H / 2 + 4); tft.print(line);
    int cx = cornerX[c], cy = cornerY[c]; uint16_t mark = C565(255, 0, 255);
    tft.drawCircle(cx, cy, 10, mark); tft.drawLine(cx - 14, cy, cx + 14, cy, mark); tft.drawLine(cx, cy - 14, cx, cy + 14, mark);
    while (!touchPressed()) delay(10);
    uint32_t sumX = 0, sumY = 0; int n = 0; unsigned long t0 = millis();
    while (touchPressed() && millis() - t0 < 3000) { uint16_t x, y; if (touchRawSample(x, y)) { sumX += x; sumY += y; n++; } delay(5); }
    if (n == 0) { c--; delay(400); continue; }
    rawPts[c][0] = (float)sumX / n; rawPts[c][1] = (float)sumY / n;
    tft.fillCircle(cx, cy, 6, C565(0, 200, 0));
    while (touchPressed()) delay(10);
    delay(200);
  }
  float scr[4][2] = {{(float)cornerX[0], (float)cornerY[0]}, {(float)cornerX[1], (float)cornerY[1]}, {(float)cornerX[2], (float)cornerY[2]}, {(float)cornerX[3], (float)cornerY[3]}};
  const int triA[3] = {0, 1, 2}; const int triB[3] = {1, 3, 2};
  float coef[6] = {0, 0, 0, 0, 0, 0}; bool ok = true;
  for (int half = 0; half < 2 && ok; half++) {
    const int* tri = half ? triB : triA; float r[3][2], sxA[3], syA[3], ax[3], ay[3];
    for (int i = 0; i < 3; i++) { r[i][0] = rawPts[tri[i]][0]; r[i][1] = rawPts[tri[i]][1]; sxA[i] = scr[tri[i]][0]; syA[i] = scr[tri[i]][1]; }
    ok = solveAxis(r, sxA, ax) && solveAxis(r, syA, ay);
    if (ok) for (int i = 0; i < 3; i++) { coef[i] += ax[i] / 2; coef[3 + i] += ay[i] / 2; }
  }
  tft.fillScreen(colBg()); tft.setTextColor(TFT_WHITE, colBg()); tft.setFreeFont(&FreeSansBold12pt7b);
  if (ok) { memcpy(S.cal, coef, sizeof(coef)); S.calValid = true; saveProgress(); tft.setCursor((W - tft.textWidth("Calibration saved.")) / 2, H / 2); tft.print("Calibration saved."); }
  else { tft.setCursor((W - tft.textWidth("Calibration failed.")) / 2, H / 2); tft.print("Calibration failed."); }
  delay(1000);
}

// --- drawing ---
void drawCenteredStr(const String& s, int cx, int baselineY) { int w = tft.textWidth(s); tft.setCursor(cx - w / 2, baselineY); tft.print(s); }
int wrapText(const String& text, int maxW, String* lines, int maxLines) {
  int count = 0; String cur = ""; int start = 0;
  while (start <= (int)text.length() && count < maxLines) {
    int sp = text.indexOf(' ', start);
    String word = (sp < 0) ? text.substring(start) : text.substring(start, sp);
    if (word.length() > 0) {
      String trial = (cur.length() == 0) ? word : cur + " " + word;
      if (tft.textWidth(trial) <= maxW || cur.length() == 0) cur = trial;
      else { lines[count++] = cur; cur = word; if (count >= maxLines) return count; }
    }
    if (sp < 0) break;
    start = sp + 1;
  }
  if (cur.length() > 0 && count < maxLines) lines[count++] = cur;
  return count;
}
String capFirst(const char* s) { String r = String(s); if (r.length()) r.setCharAt(0, toupper(r.charAt(0))); return r; }

void drawOption(int which) {
  int y = (which == 0) ? 36 : 124;
  int idx = deckOrder[curPos()];
  String text = capFirst(which == 0 ? qA(idx) : qB(idx));
  uint16_t bg = (picked == which) ? colPicked() : (which == 0 ? colA() : colB());
  tft.fillRoundRect(6, y, 308, 76, 10, bg);
  if (picked == which) tft.drawRoundRect(6, y, 308, 76, 10, TFT_WHITE);
  String lines[5]; int count = 0, lineH = 19;
  tft.setFreeFont(&FreeSansBold12pt7b); count = wrapText(text, 284, lines, 5);
  if (count * lineH > 62) { tft.setFreeFont(&FreeSansBold9pt7b); count = wrapText(text, 284, lines, 5); lineH = 16; }
  tft.setTextColor(TFT_WHITE, bg);
  int yy = y + 14 + (62 - count * lineH) / 2 + lineH - 5;
  for (int i = 0; i < count; i++) { drawCenteredStr(lines[i], 160, yy); yy += lineH; }
}
void drawGame() {
  tft.fillScreen(colBg());
  uint16_t hdr = S.adult ? C565(84, 26, 34) : colHeader();
  tft.fillRect(0, 0, SCR_W, 30, hdr);
  tft.setTextColor(TFT_WHITE, hdr); tft.setFreeFont(&FreeSansBold9pt7b);
  tft.setCursor(8, 20); tft.print(S.adult ? "Would You Rather? 18+" : "Would You Rather?");
  String pill = String(curPos() + 1) + " / 1000";
  int pw = tft.textWidth(pill) + 14; int px = SCR_W - 6 - pw;
  tft.fillRoundRect(px, 5, pw, 20, 10, TFT_WHITE); tft.setTextColor(colBg(), TFT_WHITE);
  tft.setCursor(px + 7, 20); tft.print(pill);
  drawOption(0); drawOption(1);
  tft.fillCircle(160, 118, 15, TFT_WHITE); tft.setTextColor(colBg(), TFT_WHITE); tft.setFreeFont(&FreeSansBold9pt7b);
  drawCenteredStr("OR", 160, 124);
  // footer buttons
  tft.fillRoundRect(6, 208, 96, 28, 7, colBtn()); tft.setTextColor(colMuted(), colBtn()); tft.setFreeFont(&FreeSansBold9pt7b); drawCenteredStr("SHUFFLE", 54, 227);
  tft.fillRoundRect(110, 208, 84, 28, 7, colBtn()); tft.setTextColor(colMuted(), colBtn()); drawCenteredStr("BACK", 152, 227);
  tft.fillRoundRect(202, 208, 112, 28, 7, C565(55,201,120)); tft.setTextColor(C565(6,43,22), C565(55,201,120)); drawCenteredStr("NEXT >", 258, 227);
}
void drawEnd() {
  tft.fillScreen(colBg()); tft.setTextColor(TFT_WHITE, colBg()); tft.setFreeFont(&FreeSansBold18pt7b);
  drawCenteredStr("You did them all!", 160, 84);
  tft.setTextColor(colMuted(), colBg()); tft.setFreeFont(&FreeSans9pt7b);
  drawCenteredStr("All 1000 questions played.", 160, 112);
  drawCenteredStr("Shuffle to play again - repeats are OK now!", 160, 130);
  tft.fillRoundRect(65, 148, 190, 48, 10, C565(55,201,120)); tft.setTextColor(C565(6,43,22), C565(55,201,120)); tft.setFreeFont(&FreeSansBold12pt7b);
  drawCenteredStr("SHUFFLE AGAIN", 160, 178);
}
bool inRect(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && x < rx + rw && y >= ry && y < ry + rh; }
int zoneAt(int x, int y) {
  if (endScreen) { if (inRect(x, y, 65, 148, 190, 48)) return 6; return 0; }
  if (inRect(x, y, 196, 0, 124, 30)) return 7;   // counter pill: hidden deck switch
  if (inRect(x, y, 6, 36, 308, 76)) return 1;
  if (inRect(x, y, 6, 124, 308, 76)) return 2;
  if (inRect(x, y, 6, 208, 96, 28)) return 3;
  if (inRect(x, y, 110, 208, 84, 28)) return 4;
  if (inRect(x, y, 202, 208, 112, 28)) return 5;
  return 0;
}
int pillTaps = 0;
unsigned long pillLastTap = 0;
void toggleDeck() {
  saveProgress();
  S.adult = !S.adult;
  if (curSeed() == 0) { curSeed() = esp_random(); if (curSeed() == 0) curSeed() = 13579; }
  picked = -1; endScreen = false;
  buildDeck(); saveProgress();
  tft.fillScreen(colBg()); tft.setTextColor(TFT_WHITE, colBg()); tft.setFreeFont(&FreeSansBold18pt7b);
  drawCenteredStr(S.adult ? "ADULT MODE" : "KIDS MODE", 160, 128);
  delay(900);
  drawGame();
}
void tapAction(int zone) {
  if (zone == 7) {
    unsigned long now = millis();
    if (now - pillLastTap > 3000) pillTaps = 0;
    pillLastTap = now;
    if (++pillTaps >= 20) { pillTaps = 0; toggleDeck(); }
    return;
  }
  if (endScreen) { if (zone == 6) { doShuffle(); drawGame(); } return; }
  if (zone == 1) { picked = 0; drawGame(); }
  else if (zone == 2) { picked = 1; drawGame(); }
  else if (zone == 3) { doShuffle(); drawGame(); }
  else if (zone == 4) { if (curPos() > 0) { curPos()--; picked = -1; saveProgress(); drawGame(); } }
  else if (zone == 5) {
    picked = -1;
    if (curPos() >= curCount() - 1) { endScreen = true; drawEnd(); }
    else { curPos()++; saveProgress(); drawGame(); }
  }
}
// --- BOOT button (GPIO0): recalibration trigger ---
bool bootPrevHigh = true;
void serviceBootButton() {
  bool high = digitalRead(BOOT_BTN_PIN) == HIGH;
  if (bootPrevHigh && !high) {           // falling edge = press
    delay(30);                            // debounce
    if (digitalRead(BOOT_BTN_PIN) == LOW) {
      pActive = false; pZone = 0;
      runCalibration();
      if (endScreen) drawEnd(); else drawGame();
      while (digitalRead(BOOT_BTN_PIN) == LOW) delay(10);
    }
  }
  bootPrevHigh = digitalRead(BOOT_BTN_PIN) == HIGH;
}

void serviceTouch() {
  if (!pActive) { int x, y; if (readTouch(x, y)) { pActive = true; pStart = millis(); pZone = zoneAt(x, y); } return; }
  if (!touchPressed()) { int z = pZone; pActive = false; pZone = 0; if (z) tapAction(z); }
}

void setup() {
  // --- CYD-Launcher return snippet -------------------------------------
  // If this app was launched by CYD-Launcher, the Launcher lives in the
  // other OTA slot. Point the NEXT boot back at it, so a restart or
  // power cycle returns to the Launcher instead of this app. This boot
  // keeps running the app normally; the snippet only chooses what the
  // next boot starts. The 0xE9 check (first byte of a real ESP32 app
  // image) makes it a no-op when the other slot is empty -- e.g. the
  // app was flashed by USB on its own -- so it is safe to leave in.
  // Full explanation: README.md, "CYD-Launcher".
  const esp_partition_t *run = esp_ota_get_running_partition();
  const esp_partition_t *prev = esp_ota_get_next_update_partition(run);
  if (prev) { uint8_t magic = 0; esp_partition_read(prev, 0, &magic, 1); if (magic == 0xE9) esp_ota_set_boot_partition(prev); }
  loadSettings();
  tft.init(); tft.setRotation(1); tft.invertDisplay(false);
  initBacklight();
  pinMode(TOUCH_CS_PIN, OUTPUT); digitalWrite(TOUCH_CS_PIN, HIGH);
  pinMode(TOUCH_CLK_PIN, OUTPUT); digitalWrite(TOUCH_CLK_PIN, LOW);
  pinMode(TOUCH_MOSI_PIN, OUTPUT); pinMode(TOUCH_MISO_PIN, INPUT); pinMode(TOUCH_IRQ_PIN, INPUT);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  if (S.seed == 0) { S.seed = esp_random(); if (S.seed == 0) S.seed = 2463534242UL; saveProgress(); }
  buildDeck();
  bool bootHeld = digitalRead(BOOT_BTN_PIN) == LOW;
  if (!S.calValid || bootHeld) runCalibration();
  drawGame();
}
void loop() { serviceBootButton(); serviceTouch(); delay(5); }
