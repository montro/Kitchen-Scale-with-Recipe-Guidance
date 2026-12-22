/*
  Küchenwaage mit Rezeptführung - Akkubetrieb mit Deep Sleep

  Hardware:  Seeed Studio XIAO ESP32-C3 (LiPo an den BAT-Pads)
             HX711 + Wägezelle
             OLED 0.96" 128x64 I2C (SSD1306-kompatibel)
             Drehgeber mit Taster (EC11)
             100k Pull-up von D3 nach 3V3 (für zuverlässiges Aufwachen)

  Arduino IDE:
    Board:   "XIAO_ESP32C3"
    Bibliotheken: "U8g2" (olikraus), "HX711 Arduino Library" (Bogdan Necula)

  Bedienung:
    Waage:         Drehen = Seite wechseln (Waage / Rezepte / Einstellungen)
                   Knopf = Tara, langer Druck = Schlafmodus
    Listen:        Drehen = auswählen, Knopf = öffnen, lang drücken = zurück
    Rezept:        Menge wählen, Behälter hinstellen, Knopf = Start,
                   Knopf = nächste Zutat, lang drücken = Abbruch
                   Nach der letzten Zutat zurück zur Waage
    Schlafmodus:   Nach 3 Minuten ohne Bedienung/Gewichtsänderung (Display wird
                   vorher gedimmt). Aufwecken nur per Knopfdruck.
*/

#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <HX711.h>
#include <Preferences.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <limits.h>
#include <math.h>

// Muss VOR der ersten Funktion stehen (Arduino erzeugt sonst fehlerhafte Prototypen)
enum BtnEvent { BTN_NONE, BTN_SHORT, BTN_LONG };

// ====================================================================
//                    HIER DEINE REZEPTE EINTRAGEN
// ====================================================================
// Eine Zeile pro Rezept, jede Zeile endet mit \n und steht in Anführungszeichen:
//   "Rezeptname|Zutat:Gramm|Zutat:Gramm|...\n"
// Zeilen, die mit # beginnen, werden ignoriert. Max. 20 Rezepte, je 16 Zutaten.
// Nach dem Ändern den Sketch einfach neu hochladen.
const char RECIPES[] =
  "Brötchenteig|Dinkelmehl:500|Salz:10|Zucker:10|Hefe:10|Sauerteig:50|Wasser:350\n"
  // "# Vorlage|Zutat 1:100|Zutat 2:50|Zutat 3:20\n"
  // Weitere Rezepte hier als neue Zeile einfügen
  ;
// ====================================================================

// ======================= PIN-BELEGUNG (GPIO-Nummern) =======================
#define PIN_HX_DT    3    // D1   HX711 DT  (DOUT)
#define PIN_HX_SCK   4    // D2   HX711 SCK
#define PIN_ENC_SW   5    // D3   Drehgeber-Taster  (Wake-Pin: muss GPIO0..5 sein!)
#define PIN_ENC_A    20   // D7   Drehgeber A (CLK)
#define PIN_ENC_B    10   // D10  Drehgeber B (DT)
// I2C-Display: SDA = GPIO6 (D4), SCL = GPIO7 (D5)

// ============================ EINSTELLUNGEN ================================
#define ENC_STEPS_PER_DETENT 4
#define ENC_REVERSE          false
#define LONG_PRESS_MS        800
const float DEFAULT_CAL_FACTOR = 420.0f;

#define IDLE_DIM_MS      60000UL    // nach 1 Minute Display dimmen
#define IDLE_SLEEP_MS    180000UL   // nach 3 Minuten Deep Sleep
#define ACTIVITY_WEIGHT_G 3.0f      // Gewichtsänderung, die als "Aktivität" zählt


#define MAX_RECIPES 20
#define MAX_ING     16

// ================================ OBJEKTE ==================================
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
HX711 hx;
Preferences prefs;

#define F6  u8g2_font_6x12_tf
#define FM  u8g2_font_helvB12_tf
#define FL  u8g2_font_helvB18_tf
#define FS  u8g2_font_logisoso20_tn
#define FB  u8g2_font_logisoso32_tn

// ============================== REZEPTDATEN ================================
struct Ingredient { char name[32]; float grams; };
struct Recipe     { char name[32]; uint8_t count; Ingredient ing[MAX_ING]; };
Recipe recipes[MAX_RECIPES];
int recipeCount = 0;

// ============================== WAAGE ======================================
float calFactor = DEFAULT_CAL_FACTOR;
bool  calibrated = false;
float tareRaw = 0;
long  rawLast = 0;
float rawAvg = 0;
float weightG = 0;
float shownF = 0;
bool  scaleOk = true;
uint32_t lastSampleMs = 0;
#define AVG_N 4
long rawBuf[AVG_N];
int  rawIdx = 0, rawFill = 0;

// ============================== ENCODER ====================================
volatile int32_t encAccum = 0;
volatile uint8_t encState = 0;

void IRAM_ATTR encISR() {
  static const int8_t tbl[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
  encState = ((encState << 2) | (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B)) & 0x0F;
  encAccum += tbl[encState];
}

int readEncoder() {
  noInterrupts();
  int32_t a = encAccum;
  int steps = a / ENC_STEPS_PER_DETENT;
  encAccum -= steps * ENC_STEPS_PER_DETENT;
  interrupts();
  if (ENC_REVERSE) steps = -steps;
  return steps;
}

BtnEvent readButton() {
  static bool lastRaw = HIGH, stable = HIGH, longFired = false;
  static uint32_t lastChange = 0, pressedAt = 0;
  bool raw = digitalRead(PIN_ENC_SW);
  uint32_t now = millis();
  if (raw != lastRaw) { lastRaw = raw; lastChange = now; }
  if (now - lastChange > 25 && raw != stable) {
    stable = raw;
    if (stable == LOW) { pressedAt = now; longFired = false; }
    else if (!longFired) return BTN_SHORT;
  }
  if (stable == LOW && !longFired && now - pressedAt > LONG_PRESS_MS) {
    longFired = true;
    return BTN_LONG;
  }
  return BTN_NONE;
}

// ============================ ZUSTANDSMASCHINE =============================
enum Screen : uint8_t {
  SCR_HOME, SCR_RECIPE_LIST, SCR_RECIPE_FACTOR, SCR_RECIPE_READY, SCR_RECIPE_RUN, SCR_RECIPE_DONE,
  SCR_SETTINGS, SCR_BRIGHT, SCR_CAL_EMPTY, SCR_CAL_WEIGHT, SCR_CAL_DONE
};
Screen scr = SCR_HOME;
int homePage = 0;      // 0 Waage, 1 Rezepte, 2 Einstellungen
int sel = 0;
int curRecipe = 0, stepIdx = 0;
float factor = 1.0f;
float baseline = 0;
uint8_t bri = 80, savedBri = 80;
float calOffset = 0, calNoiseG = 0;
uint16_t calWeight = 500;
uint32_t lastRotMs = 0;
uint32_t doneAt = 0;
uint32_t lastActivity = 0;
float lastActW = 0;
bool dimmed = false;

static int wrapIdx(int v, int n) { v %= n; if (v < 0) v += n; return v; }

// ============================== HILFSFUNKTIONEN ============================
void setBrightness(uint8_t pct) {
  int c = pct * 255 / 100;
  if (c < 1) c = 1;
  u8g2.setContrast(c);
}

void fitText(char* s, int maxW) {
  int len = strlen(s);
  while (len > 0 && u8g2.getUTF8Width(s) > maxW) {
    len--;
    while (len > 0 && (s[len] & 0xC0) == 0x80) len--;
    s[len] = 0;
  }
}

void drawCentered(const char* s, int y) {
  int w = u8g2.getUTF8Width(s);
  u8g2.drawUTF8((128 - w) / 2, y, s);
}

void fmtG(char* buf, size_t n, float v) {
  if (fabsf(v - roundf(v)) < 0.05f) snprintf(buf, n, "%d", (int)lroundf(v));
  else snprintf(buf, n, "%.1f", v);
}

void showMsg(const char* l1, const char* l2) {
  u8g2.clearBuffer();
  u8g2.setFont(FM);
  drawCentered(l1, 30);
  u8g2.setFont(F6);
  drawCentered(l2, 50);
  u8g2.sendBuffer();
}

// ============================== WAAGE LESEN ================================
void updateScale() {
  if (!hx.is_ready()) {
    if (millis() - lastSampleMs > 1500) scaleOk = false;
    return;
  }
  long r = hx.read();
  lastSampleMs = millis();
  scaleOk = true;
  rawLast = r;
  if (rawFill > 0 && fabsf((float)r - rawAvg) > 8.0f * fabsf(calFactor)) { rawFill = 0; rawIdx = 0; }
  rawBuf[rawIdx] = r;
  rawIdx = (rawIdx + 1) % AVG_N;
  if (rawFill < AVG_N) rawFill++;
  double s = 0;
  for (int i = 0; i < rawFill; i++) s += rawBuf[i];
  rawAvg = s / rawFill;
  weightG = (rawAvg - tareRaw) / calFactor;
  if (fabsf(weightG - shownF) > 0.6f) shownF = weightG;
}

void tareNow() {
  tareRaw = rawAvg;
  weightG = 0;
  shownF = 0;
  lastActW = 0;
}

bool measureRaw(int n, float &avg, long &noise) {
  long mn = LONG_MAX, mx = LONG_MIN;
  double sum = 0;
  for (int i = 0; i < n + 2; i++) {
    uint32_t t = millis();
    while (!hx.is_ready()) {
      if (millis() - t > 1500) return false;
      delay(2);
    }
    long r = hx.read();
    if (i < 2) continue;
    sum += r;
    if (r < mn) mn = r;
    if (r > mx) mx = r;
  }
  avg = sum / n;
  noise = mx - mn;
  rawFill = 0; rawIdx = 0;
  return true;
}

// ============================== REZEPTE ====================================
int parseRecipes(const String& text) {
  recipeCount = 0;
  int pos = 0, len = text.length();
  while (pos < len && recipeCount < MAX_RECIPES) {
    int nl = text.indexOf('\n', pos);
    if (nl < 0) nl = len;
    String line = text.substring(pos, nl);
    pos = nl + 1;
    line.trim();
    if (line.length() == 0 || line[0] == '#') continue;

    Recipe &r = recipes[recipeCount];
    r.name[0] = 0;
    r.count = 0;
    int p = 0;
    bool first = true;
    int ll = line.length();
    while (p <= ll) {
      int bar = line.indexOf('|', p);
      if (bar < 0) bar = ll;
      String part = line.substring(p, bar);
      p = bar + 1;
      part.trim();
      if (first) {
        strlcpy(r.name, part.c_str(), sizeof(r.name));
        first = false;
      } else if (r.count < MAX_ING && part.length()) {
        int c = part.lastIndexOf(':');
        if (c > 0) {
          String nm = part.substring(0, c);
          String g = part.substring(c + 1);
          nm.trim(); g.trim(); g.replace(',', '.');
          float v = g.toFloat();
          if (v > 0 && nm.length()) {
            strlcpy(r.ing[r.count].name, nm.c_str(), sizeof(r.ing[r.count].name));
            r.ing[r.count].grams = v;
            r.count++;
          }
        }
      }
      if (bar >= ll) break;
    }
    if (r.name[0] && r.count > 0) recipeCount++;
  }
  return recipeCount;
}

float recipeTotal(const Recipe& r) {
  float t = 0;
  for (int i = 0; i < r.count; i++) t += r.ing[i].grams;
  return t * factor;
}

// ============================== SCHLAFMODUS ================================
void goToSleep() {
  showMsg("Schlafmodus", "Knopf = aufwecken");
  delay(1200);

  u8g2.setPowerSave(1);
  detachInterrupt(digitalPinToInterrupt(PIN_ENC_A));
  detachInterrupt(digitalPinToInterrupt(PIN_ENC_B));
  hx.power_down();                                   // HX711 aus (SCK bleibt HIGH)

  uint32_t t = millis();                             // Knopf erst loslassen lassen
  while (digitalRead(PIN_ENC_SW) == LOW && millis() - t < 5000) delay(10);

  gpio_hold_en((gpio_num_t)PIN_HX_SCK);              // SCK im Schlaf auf HIGH halten
  gpio_pullup_en((gpio_num_t)PIN_ENC_SW);
  gpio_hold_en((gpio_num_t)PIN_ENC_SW);
  gpio_deep_sleep_hold_en();
  esp_deep_sleep_enable_gpio_wakeup(1ULL << PIN_ENC_SW, ESP_GPIO_WAKEUP_GPIO_LOW);
  esp_deep_sleep_start();
}

void noteActivity() {
  lastActivity = millis();
  if (dimmed) { dimmed = false; setBrightness(bri); }
}

// ============================== ZEICHNEN ===================================
void drawDots(int cur) {
  for (int i = 0; i < 3; i++) {
    int x = 108 + i * 8;
    if (i == cur) u8g2.drawDisc(x, 5, 2);
    else u8g2.drawCircle(x, 5, 2);
  }
}

void drawHome() {
  u8g2.setFont(F6);
  drawDots(homePage);
  if (homePage == 0) {
    u8g2.drawUTF8(0, 10, "Waage");
    if (!scaleOk) { if ((millis() / 500) % 2) u8g2.drawUTF8(38, 10, "HX711?"); }
    else if (!calibrated) u8g2.drawUTF8(38, 10, "Kal.?");
    int g = (int)lroundf(shownF);
    char buf[12];
    snprintf(buf, sizeof(buf), "%d", abs(g));
    u8g2.setFont(FB);
    int w = u8g2.getStrWidth(buf);
    int x = 104 - w;
    u8g2.drawStr(x, 60, buf);
    if (g < 0) u8g2.drawBox(x - 12, 44, 9, 4);
    u8g2.setFont(FM);
    u8g2.drawStr(108, 60, "g");
  } else if (homePage == 1) {
    u8g2.drawUTF8(0, 10, "Rezepte");
    u8g2.setFont(FL);
    drawCentered("Rezepte", 40);
    u8g2.setFont(F6);
    char buf[24];
    snprintf(buf, sizeof(buf), "%d gespeichert", recipeCount);
    drawCentered(buf, 56);
  } else {
    u8g2.drawUTF8(0, 10, "Einstellungen");
    u8g2.setFont(FM);
    drawCentered("Einstellungen", 38);
    u8g2.setFont(F6);
    drawCentered("Display, Kalibrierung", 56);
  }
}

void drawList(const char* title, int n, const char* (*getter)(int), int selIdx) {
  u8g2.setFont(F6);
  u8g2.drawUTF8(0, 10, title);
  u8g2.drawHLine(0, 13, 128);
  int top = selIdx >= 4 ? selIdx - 3 : 0;
  for (int row = 0; row < 4; row++) {
    int i = top + row;
    if (i >= n) break;
    int y = 25 + 12 * row;
    char buf[34];
    strlcpy(buf, getter(i), sizeof(buf));
    fitText(buf, 120);
    if (i == selIdx) {
      u8g2.drawBox(0, y - 10, 128, 12);
      u8g2.setDrawColor(0);
      u8g2.drawUTF8(4, y, buf);
      u8g2.setDrawColor(1);
    } else {
      u8g2.drawUTF8(4, y, buf);
    }
  }
}

const char* recipeItem(int i) { return i < recipeCount ? recipes[i].name : "<< Zurück"; }
const char* settingsItem(int i) {
  static const char* it[] = {"Helligkeit", "Kalibrierung", "<< Zurück"};
  return it[i];
}

void drawHeader(const char* left, const char* rightInv) {
  u8g2.setFont(F6);
  char nm[34];
  strlcpy(nm, left, sizeof(nm));
  fitText(nm, rightInv ? 78 : 120);
  u8g2.drawUTF8(0, 10, nm);
  if (rightInv) {
    int w = u8g2.getUTF8Width(rightInv) + 6;
    u8g2.drawBox(128 - w, 0, w, 12);
    u8g2.setDrawColor(0);
    u8g2.drawUTF8(128 - w + 3, 10, rightInv);
    u8g2.setDrawColor(1);
  }
  u8g2.drawHLine(0, 13, 128);
}

void drawFactor() {
  Recipe &r = recipes[curRecipe];
  drawHeader(r.name, nullptr);
  char buf[24];
  u8g2.setFont(FL);
  snprintf(buf, sizeof(buf), "× %.2f", factor);
  drawCentered(buf, 40);
  u8g2.setFont(F6);
  char t[16];
  fmtG(t, sizeof(t), recipeTotal(r));
  snprintf(buf, sizeof(buf), "Gesamt %s g", t);
  drawCentered(buf, 55);
}

void drawReady() {
  Recipe &r = recipes[curRecipe];
  drawHeader(r.name, nullptr);
  u8g2.setFont(F6);
  drawCentered("Behälter auf die", 28);
  drawCentered("Waage stellen", 40);
  drawCentered("Knopf = Start", 58);
}

void drawRun() {
  Recipe &r = recipes[curRecipe];
  Ingredient &ing = r.ing[stepIdx];
  float target = ing.grams * factor;
  float added = shownF - baseline;
  if (added < 0) added = 0;
  float tol = max(1.0f, target * 0.01f);
  bool ok = fabsf(added - target) <= tol;
  bool over = added > target + tol;

  char step[12];
  snprintf(step, sizeof(step), "%d/%d", stepIdx + 1, r.count);
  drawHeader(r.name, over ? "ZU VIEL" : (ok ? "OK" : step));

  char nm[34];
  strlcpy(nm, ing.name, sizeof(nm));
  u8g2.setFont(FM);
  fitText(nm, 128);
  u8g2.drawUTF8(0, 29, nm);

  char buf[24];
  u8g2.setFont(FS);
  snprintf(buf, sizeof(buf), "%d", (int)lroundf(added));
  u8g2.drawStr(0, 53, buf);

  char t[16];
  fmtG(t, sizeof(t), target);
  snprintf(buf, sizeof(buf), "/ %s g", t);
  u8g2.setFont(FM);
  u8g2.drawStr(128 - u8g2.getStrWidth(buf), 52, buf);

  u8g2.drawFrame(0, 56, 128, 8);
  float ratio = target > 0 ? added / target : 0;
  if (ratio > 1) ratio = 1;
  int w = (int)(124 * ratio);
  if (w > 0) u8g2.drawBox(2, 58, w, 4);
}

void drawDone() {
  Recipe &r = recipes[curRecipe];
  drawHeader(r.name, nullptr);
  u8g2.setFont(FL);
  drawCentered("Fertig!", 38);
  u8g2.setFont(F6);
  char t[16], buf[28];
  fmtG(t, sizeof(t), recipeTotal(r));
  snprintf(buf, sizeof(buf), "Gesamt %s g", t);
  drawCentered(buf, 52);
  drawCentered("Knopf = zur Waage", 64);
}

void drawBright() {
  u8g2.setFont(F6);
  u8g2.drawUTF8(0, 10, "Helligkeit");
  u8g2.drawHLine(0, 13, 128);
  char buf[12];
  snprintf(buf, sizeof(buf), "%d %%", bri);
  u8g2.setFont(FL);
  drawCentered(buf, 40);
  u8g2.drawFrame(8, 46, 112, 8);
  u8g2.drawBox(10, 48, (108 * bri) / 100, 4);
  u8g2.setFont(F6);
  drawCentered("Knopf=OK  lang=Abbruch", 64);
}

void drawCalEmpty() {
  u8g2.setFont(F6);
  u8g2.drawUTF8(0, 10, "Kalibrierung 1/2");
  u8g2.drawHLine(0, 13, 128);
  char buf[32];
  drawCentered("Waage komplett leeren", 27);
  snprintf(buf, sizeof(buf), "Rohwert %ld", rawLast);
  drawCentered(buf, 42);
  drawCentered("Knopf = Nullpunkt", 58);
}

void drawCalWeight() {
  u8g2.setFont(F6);
  u8g2.drawUTF8(0, 10, "Kalibrierung 2/2");
  u8g2.drawHLine(0, 13, 128);
  char buf[32];
  drawCentered("Testgewicht auflegen", 25);
  u8g2.setFont(FM);
  snprintf(buf, sizeof(buf), "%u g", calWeight);
  drawCentered(buf, 43);
  u8g2.setFont(F6);
  snprintf(buf, sizeof(buf), "Diff %ld cnt", (long)(rawLast - calOffset));
  drawCentered(buf, 55);
  drawCentered("Drehen=Gewicht Knopf=Go", 64);
}

void drawCalDone() {
  u8g2.setFont(F6);
  u8g2.drawUTF8(0, 10, "Kalibriert");
  u8g2.drawHLine(0, 13, 128);
  char buf[32];
  snprintf(buf, sizeof(buf), "Faktor %.2f", calFactor);
  u8g2.drawUTF8(0, 25, buf);
  snprintf(buf, sizeof(buf), "Rauschen %.1f g", calNoiseG);
  u8g2.drawUTF8(0, 37, buf);
  snprintf(buf, sizeof(buf), "Anzeige %d g", (int)lroundf(shownF));
  u8g2.drawUTF8(0, 49, buf);
  u8g2.drawUTF8(0, 62, "Knopf = Ende");
}

void draw() {
  u8g2.clearBuffer();
  switch (scr) {
    case SCR_HOME:          drawHome(); break;
    case SCR_RECIPE_LIST:   drawList("Rezepte", recipeCount + 1, recipeItem, sel); break;
    case SCR_RECIPE_FACTOR: drawFactor(); break;
    case SCR_RECIPE_READY:  drawReady(); break;
    case SCR_RECIPE_RUN:    drawRun(); break;
    case SCR_RECIPE_DONE:   drawDone(); break;
    case SCR_SETTINGS:      drawList("Einstellungen", 3, settingsItem, sel); break;
    case SCR_BRIGHT:        drawBright(); break;
    case SCR_CAL_EMPTY:     drawCalEmpty(); break;
    case SCR_CAL_WEIGHT:    drawCalWeight(); break;
    case SCR_CAL_DONE:      drawCalDone(); break;
  }
  u8g2.sendBuffer();
}

// ============================== BEDIENLOGIK ================================
void goHome(int page) { scr = SCR_HOME; homePage = page; }

void handleInput(int steps, BtnEvent b) {
  switch (scr) {

    case SCR_HOME:
      if (steps) homePage = wrapIdx(homePage + steps, 3);
      if (b == BTN_SHORT) {
        if (homePage == 0) tareNow();
        else if (homePage == 1) { sel = 0; scr = SCR_RECIPE_LIST; }
        else { sel = 0; scr = SCR_SETTINGS; }
      } else if (b == BTN_LONG && homePage == 0) {
        goToSleep();                            // langer Druck auf der Waage = Schlafmodus
      }
      break;

    case SCR_RECIPE_LIST:
      if (steps) sel = wrapIdx(sel + steps, recipeCount + 1);
      if (b == BTN_SHORT) {
        if (sel >= recipeCount) goHome(1);
        else { curRecipe = sel; factor = 1.0f; scr = SCR_RECIPE_FACTOR; }
      } else if (b == BTN_LONG) goHome(1);
      break;

    case SCR_RECIPE_FACTOR:
      if (steps) {
        factor += steps * 0.25f;
        if (factor < 0.25f) factor = 0.25f;
        if (factor > 10.0f) factor = 10.0f;
      }
      if (b == BTN_SHORT) scr = SCR_RECIPE_READY;
      else if (b == BTN_LONG) { scr = SCR_RECIPE_LIST; sel = curRecipe; }
      break;

    case SCR_RECIPE_READY:
      if (b == BTN_SHORT) { stepIdx = 0; baseline = shownF; scr = SCR_RECIPE_RUN; }
      else if (b == BTN_LONG) { scr = SCR_RECIPE_LIST; sel = curRecipe; }
      break;

    case SCR_RECIPE_RUN:
      if (b == BTN_SHORT) {
        if (stepIdx + 1 >= recipes[curRecipe].count) { scr = SCR_RECIPE_DONE; doneAt = millis(); }
        else { stepIdx++; baseline = shownF; }
      } else if (b == BTN_LONG) { scr = SCR_RECIPE_LIST; sel = curRecipe; }
      break;

    case SCR_RECIPE_DONE:
      if (b != BTN_NONE) goHome(0);             // zurück auf die Waage
      break;

    case SCR_SETTINGS:
      if (steps) sel = wrapIdx(sel + steps, 3);
      if (b == BTN_SHORT) {
        if (sel == 0) { savedBri = bri; scr = SCR_BRIGHT; }
        else if (sel == 1) scr = SCR_CAL_EMPTY;
        else goHome(2);
      } else if (b == BTN_LONG) goHome(2);
      break;

    case SCR_BRIGHT:
      if (steps) {
        int v = (int)bri + steps * 5;
        if (v < 5) v = 5;
        if (v > 100) v = 100;
        bri = v;
        setBrightness(bri);
      }
      if (b == BTN_SHORT) { prefs.putUChar("bri", bri); scr = SCR_SETTINGS; sel = 0; }
      else if (b == BTN_LONG) { bri = savedBri; setBrightness(bri); scr = SCR_SETTINGS; sel = 0; }
      break;

    case SCR_CAL_EMPTY:
      if (b == BTN_SHORT) {
        showMsg("Messe...", "Nullpunkt, nicht bewegen");
        delay(800);
        float avg; long noise;
        if (measureRaw(25, avg, noise)) { calOffset = avg; scr = SCR_CAL_WEIGHT; }
        else { showMsg("HX711 Fehler", "Verkabelung prüfen"); delay(2000); }
        readEncoder();
      } else if (b == BTN_LONG) { scr = SCR_SETTINGS; sel = 1; }
      break;

    case SCR_CAL_WEIGHT:
      if (steps) {
        int inc = (millis() - lastRotMs < 120) ? 10 : 1;
        lastRotMs = millis();
        int v = (int)calWeight + steps * inc;
        if (v < 1) v = 1;
        if (v > 20000) v = 20000;
        calWeight = v;
      }
      if (b == BTN_SHORT) {
        showMsg("Messe...", "Gewicht ruhig halten");
        delay(1200);
        float avg; long noise;
        if (!measureRaw(25, avg, noise)) {
          showMsg("HX711 Fehler", "Verkabelung prüfen");
          delay(2000);
        } else {
          float diff = avg - calOffset;
          if (fabsf(diff) < 200) {
            showMsg("Kein Gewicht", "erkannt - Kabel/Zelle?");
            delay(2500);
          } else {
            calFactor = diff / (float)calWeight;
            calNoiseG = fabsf((float)noise / calFactor);
            calibrated = true;
            prefs.putFloat("cal", calFactor);
            prefs.putUShort("cw", calWeight);
            tareRaw = calOffset;
            shownF = calWeight;
            scr = SCR_CAL_DONE;
          }
        }
        readEncoder();
      } else if (b == BTN_LONG) { scr = SCR_SETTINGS; sel = 1; }
      break;

    case SCR_CAL_DONE:
      if (b != BTN_NONE) { scr = SCR_SETTINGS; sel = 1; }
      break;
  }
}

// ================================= SETUP ===================================
void setup() {
  setCpuFrequencyMhz(80);                     // spart Strom, reicht völlig aus

  // Pin-Halterung aus dem Deep Sleep aufheben
  gpio_hold_dis((gpio_num_t)PIN_HX_SCK);
  gpio_hold_dis((gpio_num_t)PIN_ENC_SW);
  gpio_deep_sleep_hold_dis();

  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  pinMode(PIN_ENC_SW, INPUT_PULLUP);

  // Weck-Tastendruck abwarten, damit er nicht als Bedienung zählt
  uint32_t t0 = millis();
  while (digitalRead(PIN_ENC_SW) == LOW && millis() - t0 < 1500) delay(5);

  u8g2.setBusClock(400000);
  u8g2.begin();
  u8g2.setFontMode(1);

  prefs.begin("waage", false);
  calibrated = prefs.isKey("cal");
  calFactor = prefs.getFloat("cal", DEFAULT_CAL_FACTOR);
  if (calFactor == 0) calFactor = DEFAULT_CAL_FACTOR;
  bri = prefs.getUChar("bri", 80);
  savedBri = bri;
  calWeight = prefs.getUShort("cw", 500);
  setBrightness(bri);

  showMsg("Küchenwaage", "startet...");

  parseRecipes(String(RECIPES));

  hx.begin(PIN_HX_DT, PIN_HX_SCK);

  encState = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encISR, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encISR, CHANGE);

  float avg; long noise;
  if (measureRaw(10, avg, noise)) { tareRaw = avg; scaleOk = true; }
  else scaleOk = false;
  lastSampleMs = millis();
  readEncoder();
  goHome(0);
  lastActivity = millis();
  lastActW = 0;
}

// ================================== LOOP ===================================
void loop() {
  static uint32_t lastDraw = 0;

  updateScale();

  int steps = readEncoder();
  BtnEvent b = readButton();
  if (steps || b != BTN_NONE) {
    bool wasDimmed = dimmed;
    noteActivity();
    if (!wasDimmed) handleInput(steps, b);    // erste Bedienung weckt nur das Display
  }

  if (fabsf(weightG - lastActW) > ACTIVITY_WEIGHT_G) {
    lastActW = weightG;
    noteActivity();
  }

  if (scr == SCR_RECIPE_DONE && millis() - doneAt > 8000) goHome(0);

  uint32_t idle = millis() - lastActivity;
  if (!dimmed && idle > IDLE_DIM_MS) { dimmed = true; u8g2.setContrast(1); }
  if (idle > IDLE_SLEEP_MS) goToSleep();

  if (millis() - lastDraw >= 60) {
    lastDraw = millis();
    draw();
  }
}
