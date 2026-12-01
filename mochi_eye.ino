// ============================================================
//  MOCHI - desk companion
//  ESP32-C3 SuperMini + 1.28" GC9A01 round display
//  Modes: Eyes, Status (custom message)
//  25 reactions, idle life, night sleep
// ============================================================

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <SPI.h>
#include <time.h>
#include <vector>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeMonoBold9pt7b.h>

// ---- Your Pixel hotspot ----
const char* WIFI_SSID = "Google_Pixel10";
const char* WIFI_PASS = "1234567890";

// ---- Fallback: own hotspot if your phone's isn't found ----
const char* AP_SSID = "Mochi";
const char* AP_PASS = "12345678";

// ---- Night mode (24-hour clock) ----
const int SLEEP_HOUR = 22;      // falls asleep after 10 PM
const int WAKE_HOUR  = 7;       // wakes up at 7 AM

// ---- Display pins ----
#define TFT_SCK   4
#define TFT_MOSI  6
#define TFT_CS    7
#define TFT_DC    10
#define TFT_RST   3
#define SPI_SPEED 20000000

#define LED_PIN   8             // onboard blue LED (LOW = on)

Adafruit_GC9A01A tft(TFT_CS, TFT_DC, TFT_RST);
GFXcanvas16* eye = nullptr;     // half-height frame buffer (240 x 120)
WebServer server(80);
Preferences prefs;

// ================= Display modes =================
enum DisplayMode { MODE_EYE, MODE_STATUS };
DisplayMode displayMode = MODE_EYE;

// ================= Status =================
String stLabel = "Hello!";
String stHex = "00c2d1";
uint16_t stColor;
time_t stSince = 0;
unsigned long stSinceMs = 0;
float orbit = 0;

// ================= Idle moods (automatic only) =================
enum Mood { NORMAL, SURPRISED, HAPPY, SLEEPY, CURIOUS, SHY, ASLEEP };
Mood mood = NORMAL, nextMood = NORMAL;
unsigned long moodUntil = 0;
bool autoSlept = false;
int shySide = 1;

float lookX = 0, lookY = 0, targetX = 0, targetY = 0;
float openA = 1, happyA = 0, angryA = 0, tiredA = 0, scaleA = 1, shyA = 0;
float curSpeed = 0.35;
float jitterX = 0, jitterY = 0;
float velS = 0;
int blinkPhase = 0, pendingBlinks = 0;

unsigned long nextBlink = 0, nextJitter = 0, lastAction = 0;
unsigned long lookHoldUntil = 0, stepUntil = 0;

struct Step { float x, y; uint16_t hold; float speed; };
Step queue[12];
int qLen = 0, qPos = 0;

// ================= Reactions =================
enum Effect {
  FX_NONE,
  FX_LIKE, FX_LOVE, FX_BUBBLES, FX_RAINBOW, FX_CONFETTI, FX_DIZZY,
  FX_FIREWORKS, FX_STAR, FX_PARTY,
  FX_KISS, FX_HUG, FX_PUPPY,
  FX_LAUGH, FX_EYEROLL, FX_SILLY, FX_CRAZY, FX_SMIRK,
  FX_RAIN, FX_SNOW, FX_SUNSHINE, FX_THUNDER,
  FX_COFFEE, FX_FOCUS, FX_PING, FX_WAVE
};

struct FxName { const char* key; Effect e; };
const FxName FX_NAMES[] = {
  {"like", FX_LIKE}, {"love", FX_LOVE}, {"bubbles", FX_BUBBLES}, {"rainbow", FX_RAINBOW},
  {"confetti", FX_CONFETTI}, {"dizzy", FX_DIZZY}, {"fireworks", FX_FIREWORKS},
  {"star", FX_STAR}, {"party", FX_PARTY}, {"kiss", FX_KISS}, {"hug", FX_HUG},
  {"puppy", FX_PUPPY}, {"laugh", FX_LAUGH}, {"eyeroll", FX_EYEROLL}, {"silly", FX_SILLY},
  {"crazy", FX_CRAZY}, {"smirk", FX_SMIRK}, {"rain", FX_RAIN}, {"snow", FX_SNOW},
  {"sunshine", FX_SUNSHINE}, {"thunder", FX_THUNDER}, {"coffee", FX_COFFEE},
  {"focus", FX_FOCUS}, {"ping", FX_PING}, {"wave", FX_WAVE},
};
const int FX_NAME_COUNT = sizeof(FX_NAMES) / sizeof(FX_NAMES[0]);

Effect fx = FX_NONE;
unsigned long fxStart = 0, fxDur = 0, nextSpawn = 0;
float eyeShiftY = 0;
int fwIdx = 0;
bool partyBurst2 = false;

// ================= Particles =================
enum PKind { K_BUBBLE, K_HEART, K_CONF, K_SPARK, K_RAIN, K_SNOW, K_DROP };
struct Part { float x, y, vx, vy, g, r, phase, life, maxLife; uint16_t c; uint8_t kind; bool on; };
const int PMAX = 70;
Part parts[PMAX];

// ================= Colours =================
uint16_t GREY, BUBBLE_C, RAINBOW[6];
uint16_t PINK, PINK_G1, PINK_G2, PINK_GLINT, BLUSH, BLUSH_L, TEAR;
uint16_t GOLD, GOLD_G1, GOLD_G2, CLOUD, BROWN, BROWN_D, BROWN_L, STEAM;
uint16_t ICE, ICE_G1, ICE_G2, ICE_GLINT;
uint16_t irisMain, glow1, glow2, glint;
String irisHex = "00e5ff";

String ipText, wifiText;
String overlayText = "";
unsigned long overlayUntil = 0;
unsigned long lastFrame = 0;

// ============================================================
//  Helpers
// ============================================================
uint16_t hexTo565(const String& hex, float k = 1.0) {
  long v = strtol(hex.c_str(), NULL, 16);
  uint8_t r = (v >> 16) & 0xFF, g = (v >> 8) & 0xFF, b = v & 0xFF;
  return tft.color565(r * k, g * k, b * k);
}

uint16_t hexToWhite(const String& hex, float w) {
  long v = strtol(hex.c_str(), NULL, 16);
  uint8_t r = (v >> 16) & 0xFF, g = (v >> 8) & 0xFF, b = v & 0xFF;
  return tft.color565(r + (255 - r) * w, g + (255 - g) * w, b + (255 - b) * w);
}

void fillEllipse(GFXcanvas16* c, int cx, int cy, int rx, int ry, uint16_t color) {
  if (ry < 1 || rx < 1) return;
  for (int dy = -ry; dy <= ry; dy++) {
    float f = 1.0 - (float)(dy * dy) / (ry * ry);
    int dx = (int)(rx * sqrt(f));
    c->drawFastHLine(cx - dx, cy + dy, 2 * dx + 1, color);
  }
}

void thickLine(float x0, float y0, float x1, float y1, float w, uint16_t c, int oy) {
  float dx = x1 - x0, dy = y1 - y0;
  float len = sqrt(dx * dx + dy * dy);
  if (len < 0.01) return;
  float nx = -dy / len * w / 2, ny = dx / len * w / 2;
  eye->fillTriangle(x0 + nx, y0 + ny - oy, x1 + nx, y1 + ny - oy, x1 - nx, y1 - ny - oy, c);
  eye->fillTriangle(x0 + nx, y0 + ny - oy, x1 - nx, y1 - ny - oy, x0 - nx, y0 - ny - oy, c);
  eye->fillCircle(x1, y1 - oy, w / 2, c);
}

// Ring segment around (cx, cy), angles in degrees (0 = top, clockwise)
void drawArcC(float cx, float cy, int rIn, int rOut, float a0, float a1, uint16_t c, int oy) {
  for (float a = a0; a < a1; a += 3) {
    float b = fminf(a + 3.5f, a1);
    float s0 = sin(a * DEG_TO_RAD), c0 = cos(a * DEG_TO_RAD);
    float s1 = sin(b * DEG_TO_RAD), c1 = cos(b * DEG_TO_RAD);
    eye->fillTriangle(cx + s0 * rOut, cy - c0 * rOut - oy, cx + s1 * rOut, cy - c1 * rOut - oy,
                      cx + s1 * rIn,  cy - c1 * rIn - oy, c);
    eye->fillTriangle(cx + s0 * rOut, cy - c0 * rOut - oy, cx + s1 * rIn,  cy - c1 * rIn - oy,
                      cx + s0 * rIn,  cy - c0 * rIn - oy, c);
  }
}

void centerText(const String& s, int y, uint8_t size, uint16_t color) {
  int16_t x1, y1; uint16_t w, h;
  tft.setFont(NULL);
  tft.setTextSize(size);
  tft.getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  tft.setTextColor(color);
  tft.setCursor(120 - w / 2, y - h / 2);
  tft.print(s);
}

void canvasCenter(const String& s, const GFXfont* f, int cx, int cy, uint16_t color, int oy) {
  int16_t x1, y1; uint16_t w, h;
  eye->setFont(f);
  eye->setTextSize(1);
  eye->getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  eye->setTextColor(color);
  eye->setCursor(cx - w / 2 - x1, cy - h / 2 - y1 - oy);
  eye->print(s);
}

int textWidth(const String& s, const GFXfont* f) {
  int16_t x1, y1; uint16_t w, h;
  eye->setFont(f);
  eye->setTextSize(1);
  eye->getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  return w;
}

std::vector<String> wrapText(const String& text, const GFXfont* f, int maxW) {
  std::vector<String> lines;
  String line, word;
  for (size_t i = 0; i <= text.length(); i++) {
    char c = (i < text.length()) ? text[i] : ' ';
    if (c == ' ') {
      if (word.length()) {
        String test = line.length() ? line + " " + word : word;
        if (textWidth(test, f) > maxW && line.length()) {
          lines.push_back(line);
          line = word;
        } else {
          line = test;
        }
        word = "";
      }
    } else {
      word += c;
    }
  }
  if (line.length()) lines.push_back(line);
  return lines;
}

void showOverlay(const String& s, unsigned long ms) {
  overlayText = s;
  overlayUntil = millis() + ms;
}

float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

float backOut(float x) {
  const float c1 = 1.70158, c3 = c1 + 1;
  return 1 + c3 * pow(x - 1, 3) + c1 * pow(x - 1, 2);
}

// Eyes shrink away, something pops in, then the eyes come back
void popTimeline(float t, float &eyeK, float &popK) {
  eyeK = (t < 0.15) ? 1 - t / 0.15 : (t > 0.88 ? (t - 0.88) / 0.12 : 0);
  if (t < 0.10)      popK = 0;
  else if (t < 0.35) popK = backOut((t - 0.10) / 0.25);
  else if (t < 0.80) popK = 1;
  else if (t < 0.92) popK = 1 - (t - 0.80) / 0.12;
  else               popK = 0;
  eyeK = clamp01(eyeK);
  popK = fmaxf(0, popK);
}

bool isNightTime() {
  struct tm t;
  if (!getLocalTime(&t, 0)) return false;
  return (t.tm_hour >= SLEEP_HOUR || t.tm_hour < WAKE_HOUR);
}

bool thunderFlash(float t) {
  return (t > 0.20 && t < 0.26) || (t > 0.50 && t < 0.55) || (t > 0.72 && t < 0.76);
}

void drawSparkle(int x, int y, int len, uint16_t c, int oy) {
  eye->drawFastHLine(x - len, y - oy, len * 2 + 1, c);
  eye->drawFastVLine(x, y - len - oy, len * 2 + 1, c);
  eye->fillCircle(x, y - oy, 1, c);
}

// ============================================================
//  Moods (automatic)
// ============================================================
void setMood(Mood m, unsigned long ms = 0, Mood after = NORMAL) {
  mood = m;
  moodUntil = ms ? millis() + ms : 0;
  nextMood = after;
}

void enterCurious(unsigned long ms) {
  setMood(CURIOUS, ms, NORMAL);
  targetX = random(2) ? 40 : -40;
  targetY = -6;
}

void enterShy(unsigned long ms) {
  setMood(SHY, ms, NORMAL);
  shySide = random(2) ? 1 : -1;
}

void moodTargets(float &open, float &happy, float &angry, float &tired, float &scale) {
  open = 1; happy = 0; angry = 0; tired = 0; scale = 1;
  switch (mood) {
    case HAPPY:     happy = 1;                 break;
    case SLEEPY:    tired = 1; open = 0.6;     break;
    case SURPRISED: scale = 1.18;              break;
    case SHY:       happy = 0.6; open = 0.8;   break;
    case ASLEEP:    open = 0.07;               break;
    default:                                   break;
  }
}

void setIrisColor(const String& hex) {
  irisMain = hexTo565(hex);
  glow1    = hexTo565(hex, 0.32);
  glow2    = hexTo565(hex, 0.13);
  glint    = hexToWhite(hex, 0.6);
  irisHex  = hex;
}

// ============================================================
//  Particles
// ============================================================
void spawn(uint8_t kind, float x, float y, float vx, float vy, float g, float r, float maxLife, uint16_t c) {
  for (int i = 0; i < PMAX; i++) {
    if (!parts[i].on) {
      parts[i] = Part{ x, y, vx, vy, g, r, random(0, 628) / 100.0f, 0, maxLife, c, kind, true };
      return;
    }
  }
}

void clearParts() {
  for (int i = 0; i < PMAX; i++) parts[i].on = false;
}

void burstConfetti() {
  uint16_t palette[8] = { RAINBOW[0], RAINBOW[1], RAINBOW[2], RAINBOW[3],
                          RAINBOW[4], RAINBOW[5], PINK, 0xFFFF };
  for (int i = 0; i < 36; i++) {
    spawn(K_CONF, 120 + random(-10, 11), 135, random(-150, 151), random(-290, -130),
          320, 0, 6, palette[random(8)]);
  }
}

void burstFirework(float x, float y) {
  uint16_t c = random(4) == 0 ? 0xFFFF : RAINBOW[random(6)];
  for (int k = 0; k < 16; k++) {
    float a = k * TWO_PI / 16;
    float sp = random(60, 110);
    spawn(K_SPARK, x, y, cos(a) * sp, sin(a) * sp, 60, 0, random(100, 140) / 100.0, c);
  }
}

void updateParticles(float dt) {
  for (int i = 0; i < PMAX; i++) {
    Part &p = parts[i];
    if (!p.on) continue;
    p.life += dt;
    if (p.life > p.maxLife) { p.on = false; continue; }
    p.vy += p.g * dt;
    p.x  += p.vx * dt;
    p.y  += p.vy * dt;
    p.phase += 4.0 * dt;
    if ((p.vy > 0 && p.y > 275) || (p.vy < 0 && p.y < -40) || p.x < -30 || p.x > 270) p.on = false;
  }
}

// ============================================================
//  Shapes
// ============================================================
void drawHeart(float cx, float cy, float s, uint16_t c, int oy) {
  if (s < 1) return;
  float r = s * 0.55;
  eye->fillCircle(cx - s * 0.5, cy - s * 0.25 - oy, r, c);
  eye->fillCircle(cx + s * 0.5, cy - s * 0.25 - oy, r, c);
  eye->fillTriangle(cx - s, cy - s * 0.05 - oy, cx + s, cy - s * 0.05 - oy, cx, cy + s * 1.1 - oy, c);
}

void drawStar(float cx, float cy, float rOut, float rIn, float rot, uint16_t c, int oy) {
  for (int i = 0; i < 10; i++) {
    float a0 = rot + i * PI / 5, a1 = rot + (i + 1) * PI / 5;
    float r0 = (i % 2 == 0) ? rOut : rIn;
    float r1 = (i % 2 == 0) ? rIn : rOut;
    eye->fillTriangle(cx, cy - oy,
                      cx + sin(a0) * r0, cy - cos(a0) * r0 - oy,
                      cx + sin(a1) * r1, cy - cos(a1) * r1 - oy, c);
  }
}

void drawParticles(int oy) {
  for (int i = 0; i < PMAX; i++) {
    Part &p = parts[i];
    if (!p.on || p.y < -20 || p.y > 260) continue;
    switch (p.kind) {
      case K_BUBBLE: {
        int x = (int)(p.x + sin(p.phase) * 6), y = (int)p.y, r = (int)p.r;
        eye->drawCircle(x, y - oy, r, BUBBLE_C);
        if (r > 6) eye->drawCircle(x, y - oy, r - 1, glow1);
        eye->fillCircle(x - r * 0.35, y - r * 0.35 - oy, max(1, r / 4), 0xFFFF);
        break;
      }
      case K_HEART: {
        float x = p.x + sin(p.phase) * 8;
        drawHeart(x, p.y, p.r + 2, PINK_G1, oy);
        drawHeart(x, p.y, p.r, PINK, oy);
        break;
      }
      case K_CONF: {
        int w = 2 + (int)(fabsf(sin(p.phase * 2.2)) * 5);
        eye->fillRect((int)p.x - w / 2, (int)p.y - 2 - oy, w, 4, p.c);
        break;
      }
      case K_SPARK: {
        float rr = 0.6 + 2.4 * (1 - p.life / p.maxLife);
        eye->fillCircle(p.x, p.y - oy, rr, p.c);
        break;
      }
      case K_RAIN:
        eye->fillRect((int)p.x, (int)p.y - oy, 2, 9, TEAR);
        break;
      case K_SNOW:
        eye->fillCircle(p.x + sin(p.phase * 0.6) * 5, p.y - oy, p.r, 0xFFFF);
        break;
      case K_DROP:
        eye->fillTriangle(p.x - 2.5, p.y - oy, p.x + 2.5, p.y - oy, p.x, p.y - 6 - oy, TEAR);
        eye->fillCircle(p.x, p.y - oy, 2.5, TEAR);
        break;
    }
  }
}

// ---- Thumbs up ----
void thumbRect(float cx, float cy, float rx, float ry, float w, float h, float r,
               bool mirror, float s, uint16_t c, int oy) {
  float x = mirror ? cx - (rx + w) * s : cx + rx * s;
  float y = cy + ry * s;
  eye->fillRoundRect((int)x, (int)(y - oy), max(1, (int)(w * s)), max(1, (int)(h * s)),
                     max(1, (int)(r * s)), c);
}

void drawThumb(float cx, float cy, float s, bool mirror, int oy) {
  cx += mirror ? -6 * s : 6 * s;
  thumbRect(cx, cy, -33, -7,  16, 36, 5,  mirror, s, glow2, oy);
  thumbRect(cx, cy, -21, -11, 42, 40, 11, mirror, s, glow2, oy);
  thumbRect(cx, cy, -19, -42, 20, 40, 10, mirror, s, glow2, oy);
  thumbRect(cx, cy, -30, -4,  10, 30, 3,  mirror, s, glow1, oy);
  thumbRect(cx, cy, -18, -8,  36, 34, 8,  mirror, s, irisMain, oy);
  thumbRect(cx, cy, -16, -38, 14, 34, 7,  mirror, s, irisMain, oy);
  for (int k = 0; k < 3; k++) thumbRect(cx, cy, 4, k * 8, 14, 2, 1, mirror, s, 0x0000, oy);
}

// ---- Pop-in eye replacements ----
void drawHeartEye(float cx, float cy, float s, int oy) {
  drawHeart(cx, cy, s + 7, PINK_G2, oy);
  drawHeart(cx, cy, s + 3.5, PINK_G1, oy);
  drawHeart(cx, cy, s, PINK, oy);
  if (s > 10) eye->fillCircle(cx - s * 0.5, cy - s * 0.42 - oy, s * 0.16, PINK_GLINT);
}

void drawSpiral(float cx, float cy, float k, float rot, int oy) {
  for (float th = 0; th < 4 * PI; th += 0.22) {
    float r = 2.3 * th * k;
    eye->fillCircle(cx + cos(th + rot) * r, cy + sin(th + rot) * r - oy, (2 + th * 0.12) * k, irisMain);
  }
}

void drawStarEye(float cx, float cy, float k, int oy) {
  float rot = millis() / 900.0;
  float ro = 36 * k, ri = 15 * k;
  drawStar(cx, cy, ro + 7, ri + 5, rot, GOLD_G2, oy);
  drawStar(cx, cy, ro + 3, ri + 2, rot, GOLD_G1, oy);
  drawStar(cx, cy, ro, ri, rot, GOLD, oy);
  if (ro > 10) eye->fillCircle(cx - ro * 0.12, cy - ro * 0.2 - oy, ro * 0.12, 0xFFFF);
}

void drawPuppyEye(float cx, float cy, float k, int oy) {
  float r = 36 * k;
  if (r < 2) return;
  cy += sin(millis() / 120.0) * 2;                          // wobble
  eye->fillCircle(cx, cy - oy, r + 9, glow2);
  eye->fillCircle(cx, cy - oy, r + 4, glow1);
  eye->fillCircle(cx, cy - oy, r, irisMain);
  eye->fillCircle(cx - r * 0.32, cy - r * 0.32 - oy, r * 0.3, 0xFFFF);   // big shine
  eye->fillCircle(cx + r * 0.30, cy + r * 0.28 - oy, r * 0.13, 0xFFFF);  // small shine
  eye->fillCircle(cx + r * 0.05, cy - r * 0.55 - oy, r * 0.08, 0xFFFF);
}

// ---- Scenery ----
void drawRainbow(float t, int oy) {
  float a0 = -90, a1 = 90;
  if (t < 0.2)       a1 = -90 + 180 * (t / 0.2);
  else if (t > 0.85) a0 = -90 + 180 * ((t - 0.85) / 0.15);
  if (a1 <= a0) return;
  for (int k = 0; k < 6; k++) {
    int rOut = 104 - k * 5;
    drawArcC(120, 150, rOut - 5, rOut, a0, a1, RAINBOW[k], oy);
  }
  if (t > 0.2 && t < 0.85) {
    const int sx[5] = { 40, 70, 120, 170, 200 };
    const int sy[5] = { 110, 62, 38, 62, 110 };
    for (int i = 0; i < 5; i++) {
      if (((millis() / 180) + i) % 3 == 0) continue;
      drawSparkle(sx[i], sy[i], 5, 0xFFFF, oy);
    }
  }
}

void drawSun(float t, int oy) {
  float sy = (t < 0.25) ? 125 - (t / 0.25) * 65 : (t > 0.85 ? 60 + ((t - 0.85) / 0.15) * 65 : 60);
  float rot = millis() / 1500.0;
  for (int i = 0; i < 12; i++) {
    float a = rot + i * PI / 6;
    thickLine(120 + sin(a) * 28, sy - cos(a) * 28, 120 + sin(a) * 38, sy - cos(a) * 38, 4, GOLD, oy);
  }
  eye->fillCircle(120, sy - oy, 25, GOLD_G1);
  eye->fillCircle(120, sy - oy, 20, GOLD);
}

void drawFocusRings(int oy) {
  unsigned long now = millis();
  for (int k = 0; k < 3; k++) {
    float r = 50 + fmod(now / 14.0 + k * 23.3, 70);
    if (r < 116) {
      eye->drawCircle(120, 120 - oy, (int)r, glow1);
      eye->drawCircle(120, 120 - oy, (int)r - 1, glow1);
    }
  }
  for (int i = 0; i < 4; i++) {
    float a = i * HALF_PI;
    thickLine(120 + sin(a) * 104, 120 - cos(a) * 104, 120 + sin(a) * 114, 120 - cos(a) * 114, 3, irisMain, oy);
  }
}

void drawHugArms(float t, int oy) {
  float g = t < 0.3 ? t / 0.3 : (t > 0.85 ? 1 - (t - 0.85) / 0.15 : 1);
  g = clamp01(g);
  if (g < 0.02) return;
  float span = 115 * g;
  drawArcC(120, 120, 100, 117, 210, 210 + span, glow2, oy);
  drawArcC(120, 120, 104, 113, 210, 210 + span, irisMain, oy);
  drawArcC(120, 120, 100, 117, 150 - span, 150, glow2, oy);
  drawArcC(120, 120, 104, 113, 150 - span, 150, irisMain, oy);
  if (g >= 1) {
    float s = 9 * (1 + 0.12 * sin(millis() / 140.0));
    drawHeart(120, 196, s + 2, PINK_G1, oy);
    drawHeart(120, 196, s, PINK, oy);
  }
}

void drawKissHeart(float t, int oy) {
  float p = clamp01((t - 0.15) / 0.7);
  if (p <= 0 || p >= 1) return;
  float s = 5 + 26 * p;
  float x = 150 + 12 * p, y = 170 - 35 * p;
  drawHeart(x, y, s + 4, PINK_G2, oy);
  drawHeart(x, y, s + 2, PINK_G1, oy);
  drawHeart(x, y, s, PINK, oy);
}

void drawThunder(float t, int oy) {
  if (thunderFlash(t)) {
    thickLine(126, 64, 112, 88, 5, GOLD, oy);
    thickLine(112, 88, 130, 88, 5, GOLD, oy);
    thickLine(130, 88, 114, 116, 5, GOLD, oy);
    eye->drawCircle(120, 120 - oy, 118, 0xFFFF);
    eye->drawCircle(120, 120 - oy, 117, 0xFFFF);
  }
  eye->fillCircle(100, 52 - oy, 16, CLOUD);
  eye->fillCircle(122, 42 - oy, 21, CLOUD);
  eye->fillCircle(145, 52 - oy, 16, CLOUD);
  eye->fillRoundRect(84, 50 - oy, 78, 20, 10, CLOUD);
}

void drawBell(float t, int oy) {
  unsigned long now = millis();
  float shake = t < 0.65 ? sin(now / 35.0) * 4 : 0;
  float bx = 120 + shake, by = 48;
  if (t < 0.7) {
    for (int k = 1; k <= 2; k++) {
      if (((now / 220) + k) % 2 == 0) continue;
      int rr = 24 + k * 9;
      drawArcC(bx, by, rr - 2, rr, 240, 300, irisMain, oy);
      drawArcC(bx, by, rr - 2, rr, 60, 120, irisMain, oy);
    }
  }
  eye->fillCircle(bx, by - 15 - oy, 3, GOLD);
  eye->fillCircle(bx, by - oy, 15, GOLD);
  eye->fillRect(bx - 15, by - oy, 31, 11, GOLD);
  eye->fillRoundRect(bx - 19, by + 9 - oy, 39, 6, 3, GOLD);
  eye->fillCircle(bx + shake * 0.8, by + 19 - oy, 4, GOLD);
}

void drawCoffee(float t, int oy) {
  float p = clamp01(t / 0.2);
  if (t > 0.88) p = clamp01(1 - (t - 0.88) / 0.12);
  if (p < 0.02) return;
  float by = 172 + (1 - p) * 60;                            // slides up
  eye->fillCircle(146, by + 16 - oy, 10, BROWN);            // handle
  eye->fillCircle(146, by + 16 - oy, 5, 0x0000);
  eye->fillRoundRect(98, by - oy, 44, 34, 8, BROWN);        // cup
  fillEllipse(eye, 120, (int)(by + 3 - oy), 19, 4, BROWN_D);
  eye->fillRoundRect(86, by + 32 - oy, 68, 6, 3, BROWN_L);  // saucer
  if (p >= 1) {                                             // steam
    unsigned long now = millis();
    for (int w = 0; w < 3; w++) {
      float sx = 108 + w * 12;
      for (int j = 0; j < 5; j++) {
        float yy = by - 6 - j * 6;
        float xx = sx + sin(now / 250.0 + j * 0.9 + w) * 3;
        eye->fillCircle(xx, yy - oy, 2, STEAM);
      }
    }
  }
}

void drawWave(int oy) {
  float base = -15 + sin(millis() / 130.0) * 28;            // degrees from vertical
  float hx = 178, hy = 172;
  const float ang[4] = { -27, -9, 9, 27 };
  const float len[4] = { 26, 30, 29, 24 };
  for (int pass = 0; pass < 2; pass++) {
    uint16_t c = pass ? irisMain : glow2;
    float extra = pass ? 0 : 5;
    for (int f = 0; f < 4; f++) {
      float a = (base + ang[f]) * DEG_TO_RAD;
      thickLine(hx, hy, hx + sin(a) * len[f], hy - cos(a) * len[f], 8 + extra, c, oy);
    }
    float ta = (base - 80) * DEG_TO_RAD;
    thickLine(hx, hy, hx + sin(ta) * 18, hy - cos(ta) * 18, 8 + extra, c, oy);
    eye->fillCircle(hx, hy - oy, 15 + extra / 2, c);
  }
}

void drawBlush(float cxL, float cxR, float cy, float k, int oy) {
  for (int side = 0; side < 2; side++) {
    float x = side == 0 ? cxL - 6 : cxR + 6;
    fillEllipse(eye, (int)x, (int)(cy - oy), (int)(19 * k), (int)(8 * k), BLUSH);
    if (k > 0.7) {
      for (int i = -1; i <= 1; i++) {
        float lx = x + i * 8;
        thickLine(lx - 2, cy + 4, lx + 3, cy - 4, 2, BLUSH_L, oy);
      }
    }
  }
}

void drawZzz(int oy) {
  unsigned long now = millis();
  for (int i = 0; i < 3; i++) {
    float p = fmod(now / 2600.0 + i / 3.0, 1.0);
    const GFXfont* f = p < 0.33 ? &FreeSans9pt7b : (p < 0.66 ? &FreeSansBold12pt7b : &FreeSansBold18pt7b);
    canvasCenter(p < 0.33 ? "z" : "Z", f, (int)(150 + p * 45), (int)(95 - p * 55),
                 p < 0.75 ? irisMain : glow1, oy);
  }
}

// ============================================================
//  Reactions logic
// ============================================================
void startEffect(Effect e, bool byUser) {
  unsigned long now = millis();
  fx = e;
  fxStart = now;
  nextSpawn = now;
  fwIdx = 0;
  partyBurst2 = false;
  setMood(NORMAL, 0, NORMAL);
  if (byUser) lastAction = now;

  switch (e) {
    case FX_LIKE:      fxDur = 2600; break;
    case FX_LOVE:      fxDur = 4200;
      for (int i = 0; i < 9; i++)
        spawn(K_HEART, random(50, 191), 250 + i * 22 + random(0, 15), 0, -random(60, 100), 0, random(5, 10), 9, PINK);
      break;
    case FX_BUBBLES:   fxDur = 7000;
      for (int i = 0; i < 14; i++)
        spawn(K_BUBBLE, random(55, 186), 250 + i * 14 + random(0, 12), 0, -random(70, 125), 0, random(5, 14), 9, BUBBLE_C);
      break;
    case FX_RAINBOW:   fxDur = 4000; break;
    case FX_CONFETTI:  fxDur = 4500; burstConfetti(); break;
    case FX_DIZZY:     fxDur = 3400; break;
    case FX_FIREWORKS: fxDur = 5200; break;
    case FX_STAR:      fxDur = 3600; break;
    case FX_PARTY:     fxDur = 4500; burstConfetti(); break;
    case FX_KISS:      fxDur = 3000; break;
    case FX_HUG:       fxDur = 3600; break;
    case FX_PUPPY:     fxDur = 3800; break;
    case FX_LAUGH:     fxDur = 3000; break;
    case FX_EYEROLL:   fxDur = 2800; break;
    case FX_SILLY:     fxDur = 3200; break;
    case FX_CRAZY:     fxDur = 3000; break;
    case FX_SMIRK:     fxDur = 3200; break;
    case FX_RAIN:      fxDur = 5500; break;
    case FX_SNOW:      fxDur = 6500; break;
    case FX_SUNSHINE:  fxDur = 4500; break;
    case FX_THUNDER:   fxDur = 4200; break;
    case FX_COFFEE:    fxDur = 4600; break;
    case FX_FOCUS:     fxDur = 4000; break;
    case FX_PING:      fxDur = 3600; break;
    case FX_WAVE:      fxDur = 3800; break;
    default:           fxDur = 0; break;
  }
}

float fxShift() {
  switch (fx) {
    case FX_RAINBOW:   return 26;
    case FX_SUNSHINE:  return 24;
    case FX_PING:      return 24;
    case FX_THUNDER:   return 20;
    case FX_FIREWORKS: return 18;
    case FX_COFFEE:    return -16;
    default:           return 0;
  }
}

// Eye shape + gaze while a reaction plays
void fxTargets(float t, float &open, float &happy, float &angry, float &tired, float &scale,
               bool &look, float &tx, float &ty) {
  look = false;
  switch (fx) {
    case FX_LIKE: case FX_LOVE: case FX_CONFETTI: case FX_PARTY:
    case FX_HUG: case FX_LAUGH: case FX_KISS:
      happy = 1; break;
    case FX_WAVE:
      happy = 1; look = true; tx = 26; ty = 8; break;
    case FX_BUBBLES:
      happy = t < 0.3 ? 1 : 0; break;
    case FX_RAINBOW:
      if (t < 0.22) scale = 1.18; else happy = 1; break;
    case FX_FIREWORKS:
      scale = 1.15; look = true; tx = 0; ty = -14; break;
    case FX_EYEROLL: {
      tired = 0.45; open = 0.9; look = true;
      float p = clamp01((t - 0.1) / 0.7);
      float a = -p * TWO_PI;
      tx = (p >= 1) ? 0 : cos(a) * 38;
      ty = (p >= 1) ? 0 : sin(a) * 30;
      break;
    }
    case FX_SMIRK:
      happy = 0.3; look = true; tx = 30; ty = -4; break;
    case FX_RAIN:
      tired = 1; open = 0.85; look = true; tx = 0; ty = -14; break;
    case FX_SNOW:
      happy = 0.4; break;
    case FX_SUNSHINE:
      happy = 1; open = 0.85; break;
    case FX_THUNDER:
      if (thunderFlash(t)) scale = 1.2; else { tired = 0.7; open = 0.85; }
      break;
    case FX_COFFEE:
      if (t < 0.45) { tired = 1; open = 0.5; } else scale = 1.18;
      break;
    case FX_FOCUS:
      open = 0.42; angry = 0.35; break;
    case FX_PING:
      if (t < 0.3) scale = 1.15;
      look = true; tx = 0; ty = -12; break;
    default: break;
  }
}

void updateEffects(unsigned long now, float dt) {
  float t = (fx != FX_NONE && fxDur) ? (now - fxStart) / (float)fxDur : 0;
  if (fx != FX_NONE && now - fxStart > fxDur) { fx = FX_NONE; t = 0; }

  if (fx == FX_FIREWORKS) {
    const float times[5] = { 0.04, 0.22, 0.40, 0.58, 0.72 };
    if (fwIdx < 5 && t > times[fwIdx]) {
      burstFirework(random(55, 186), random(45, 91));
      fwIdx++;
    }
  }
  if (fx == FX_PARTY && !partyBurst2 && t > 0.45) {
    burstConfetti();
    partyBurst2 = true;
  }
  if (fx == FX_RAIN && t < 0.85 && now > nextSpawn) {
    spawn(K_RAIN, random(30, 211), -10, 0, random(230, 301), 0, 0, 2, TEAR);
    spawn(K_RAIN, random(30, 211), -10, 0, random(230, 301), 0, 0, 2, TEAR);
    nextSpawn = now + 40;
  }
  if (fx == FX_SNOW && t < 0.85 && now > nextSpawn) {
    spawn(K_SNOW, random(25, 216), -6, 0, random(25, 51), 0, random(15, 33) / 10.0, 9, 0xFFFF);
    nextSpawn = now + 120;
  }
  if (fx == FX_LAUGH && now > nextSpawn) {
    spawn(K_DROP, 46, 112, -random(60, 91), -80, 300, 0, 1.5, TEAR);
    spawn(K_DROP, 194, 112,  random(60, 91), -80, 300, 0, 1.5, TEAR);
    nextSpawn = now + 220;
  }

  updateParticles(dt);
  eyeShiftY += (fxShift() - eyeShiftY) * 0.15;
}

// ============================================================
//  Modes + status
// ============================================================
void setMode(DisplayMode m) {
  displayMode = m;
  prefs.putUChar("mode", (uint8_t)m);
}

String modeName() {
  return displayMode == MODE_STATUS ? "status" : "eye";
}

void setStatus(const String& label, const String& hex) {
  stLabel = label;
  stHex = hex;
  stColor = hexTo565(hex);
  stSince = time(nullptr);
  stSinceMs = millis();
  prefs.putString("stLabel", stLabel);
  prefs.putString("stHex", stHex);
  lastAction = millis();
  setMode(MODE_STATUS);
}

String statusSubtitle() {
  if (stSince > 1700000000) {
    struct tm tmv;
    localtime_r(&stSince, &tmv);
    char buf[24];
    strftime(buf, sizeof(buf), "since %I:%M %p", &tmv);
    String s(buf);
    s.replace("since 0", "since ");
    return s;
  }
  unsigned long mins = (millis() - stSinceMs) / 60000;
  if (mins == 0) return "just now";
  return "for " + String(mins) + " min";
}

// ============================================================
//  Commands from the dashboard
// ============================================================
void handleCommand(String a) {
  a.trim();
  a.toLowerCase();
  unsigned long now = millis();
  lastAction = now;

  if (mood == ASLEEP) { autoSlept = false; setMood(SURPRISED, 500, NORMAL); }
  if (displayMode != MODE_EYE) setMode(MODE_EYE);

  digitalWrite(LED_PIN, LOW);
  overlayUntil = now + 300;                    // short LED flash

  for (int i = 0; i < FX_NAME_COUNT; i++) {
    if (a == FX_NAMES[i].key) { startEffect(FX_NAMES[i].e, true); return; }
  }

  if (a == "ip") { showOverlay(ipText, 5000); return; }

  if (a == "left" || a == "right" || a == "up" || a == "down" || a == "center") {
    fx = FX_NONE;
    if (mood == SLEEPY) setMood(NORMAL, 0, NORMAL);
    if      (a == "left")   { targetX = -42; targetY = 0; }
    else if (a == "right")  { targetX =  42; targetY = 0; }
    else if (a == "up")     { targetX = 0; targetY = -36; }
    else if (a == "down")   { targetX = 0; targetY =  36; }
    else                    { targetX = 0; targetY = 0; }
    curSpeed = 0.35;
    qPos = qLen;
    lookHoldUntil = now + 2500;
  }
}

// ============================================================
//  Idle behaviour
// ============================================================
void addStep(float x, float y, uint16_t hold, float speed) {
  if (qLen < 12) queue[qLen++] = {x, y, hold, speed};
}

void randomPoint(float maxR, float &x, float &y) {
  float a = random(0, 628) / 100.0;
  float r = random((int)(maxR * 0.3), (int)maxR);
  x = cos(a) * r;
  y = sin(a) * r * 0.8;
}

void pickBehavior() {
  qLen = 0; qPos = 0;
  float x, y;

  if (mood == SLEEPY) {
    randomPoint(15, x, y);
    addStep(x, y, random(2000, 5000), 0.06);
    return;
  }

  int r = random(100);
  int dir = random(2) ? 1 : -1;

  if (r < 40) {                                          // glance
    randomPoint(42, x, y);
    addStep(x, y, random(600, 2500), random(25, 50) / 100.0);
  }
  else if (r < 55) {                                     // quick darts
    int n = random(3, 6);
    for (int i = 0; i < n; i++) {
      randomPoint(30, x, y);
      addStep(x, y, random(150, 400), 0.55);
    }
  }
  else if (r < 65) {                                     // slow scan
    addStep(-42 * dir, 0, 500, 0.12);
    addStep( 42 * dir, 0, 900, 0.05);
    addStep(0, 0, 400, 0.15);
  }
  else if (r < 73) {                                     // double-take
    addStep(40 * dir, 5, 500, 0.4);
    addStep(0, 0, 300, 0.4);
    addStep(42 * dir, 5, 900, 0.65);
    addStep(0, 0, 500, 0.3);
  }
  else if (r < 90) {                                     // stare at you
    addStep(0, 0, random(2000, 5000), 0.3);
  }
  else {                                                 // something spontaneous
    int m = random(6);
    if (m == 0)      setMood(HAPPY, 1500, NORMAL);
    else if (m == 1) setMood(SURPRISED, 600, NORMAL);
    else if (m == 2) enterCurious(2000);
    else if (m == 3) enterShy(2500);
    else {
      const Effect fun[5] = { FX_BUBBLES, FX_LAUGH, FX_EYEROLL, FX_SMIRK, FX_SILLY };
      startEffect(fun[random(5)], false);
    }
    addStep(0, 0, 1500, 0.3);
  }
}

void updateEye(unsigned long now) {
  if (moodUntil && now > moodUntil) {
    if (nextMood == HAPPY) setMood(HAPPY, 2000, NORMAL);
    else                   setMood(nextMood, 0, NORMAL);
  }

  // Night mode
  bool night = isNightTime();
  if (night && mood != ASLEEP && fx == FX_NONE && now - lastAction > 120000) {
    setMood(ASLEEP, 0, NORMAL);
    autoSlept = true;
  }
  if (mood == ASLEEP && autoSlept && !night) {
    autoSlept = false;
    lastAction = now;
    setMood(SURPRISED, 700, HAPPY);
  }

  if (mood == NORMAL && fx == FX_NONE && now - lastAction > 60000) setMood(SLEEPY, 0, NORMAL);

  bool idle = (fx == FX_NONE) && (mood == NORMAL || mood == SLEEPY);
  if (idle && now > lookHoldUntil && now > stepUntil) {
    if (qPos >= qLen) pickBehavior();
    if (qPos < qLen) {
      Step s = queue[qPos++];
      float dist = hypot(s.x - targetX, s.y - targetY);
      targetX = s.x;
      targetY = s.y;
      curSpeed = s.speed;
      stepUntil = now + s.hold;
      if (dist > 40 && blinkPhase == 0 && random(100) < 30) blinkPhase = 1;
    }
  }

  float tOpen, tHappy, tAngry, tTired, tScale;
  moodTargets(tOpen, tHappy, tAngry, tTired, tScale);

  float t = (fx != FX_NONE && fxDur) ? (now - fxStart) / (float)fxDur : 0;
  bool fxLook = false;
  float ftx = 0, fty = 0;
  if (fx != FX_NONE) fxTargets(t, tOpen, tHappy, tAngry, tTired, tScale, fxLook, ftx, fty);

  if (!idle) {
    if (fx != FX_NONE)       { targetX = fxLook ? ftx : 0; targetY = fxLook ? fty : 0; }
    else if (mood == SHY)    { targetX = shySide * 28; targetY = 24; }
    else if (mood == ASLEEP) { targetX = 0; targetY = 10; }
    else if (mood != CURIOUS){ targetX = 0; targetY = 0; }
  }

  if (now > nextJitter) {
    jitterX = random(-10, 11) / 10.0;
    jitterY = random(-10, 11) / 10.0;
    nextJitter = now + random(80, 300);
  }

  if (blinkPhase == 0 && mood != SURPRISED && mood != ASLEEP && now > nextBlink) {
    blinkPhase = 1;
    if (random(100) < 20) pendingBlinks = 1;
    nextBlink = now + (mood == SLEEPY ? random(1500, 3500) : random(2000, 6000));
  }

  if (mood == ASLEEP) tOpen = 0.07 + 0.025 * sin(now / 900.0);
  if (blinkPhase == 1) tOpen = 0.04;
  float tShy = (mood == SHY && fx == FX_NONE) ? 1 : 0;

  float prevX = lookX;
  float lookSpeed = idle || mood == CURIOUS ? curSpeed : (mood == ASLEEP ? 0.08 : 0.3);
  if (fx == FX_EYEROLL) lookSpeed = 0.35;
  if (fx == FX_SMIRK)   lookSpeed = 0.1;
  lookX += (targetX - lookX) * lookSpeed;
  lookY += (targetY - lookY) * lookSpeed;
  velS  += ((lookX - prevX) - velS) * 0.5;

  openA  += (tOpen  - openA)  * (blinkPhase ? 0.5 : 0.2);
  happyA += (tHappy - happyA) * 0.2;
  angryA += (tAngry - angryA) * 0.2;
  tiredA += (tTired - tiredA) * 0.15;
  scaleA += (tScale - scaleA) * 0.25;
  shyA   += (tShy   - shyA)   * 0.15;

  if (blinkPhase == 1 && openA < 0.12) {
    blinkPhase = 2;
  } else if (blinkPhase == 2 && openA > tOpen - 0.08) {
    blinkPhase = 0;
    if (pendingBlinks > 0) { pendingBlinks--; blinkPhase = 1; }
  }
}

// ============================================================
//  Screens
// ============================================================
void drawOverlay(int oy) {
  if (millis() >= overlayUntil || overlayText.length() == 0) return;
  int16_t x1, y1; uint16_t w, h;
  eye->setFont(NULL);
  eye->setTextSize(2);
  eye->getTextBounds(overlayText, 0, 0, &x1, &y1, &w, &h);
  eye->fillRoundRect(120 - w / 2 - 6, 196 - oy, w + 12, h + 8, 6, 0x0000);
  eye->setTextColor(0x07E0);
  eye->setCursor(120 - w / 2, 200 - oy);
  eye->print(overlayText);
}

void pushBand(int oy) {
  drawOverlay(oy);
  tft.drawRGBBitmap(0, oy, eye->getBuffer(), 240, 120);
  server.handleClient();
}

void drawRoboEye(float cx, float cy, float w, float h, bool isLeft,
                 uint16_t col, uint16_t g1, uint16_t g2, uint16_t gl,
                 float happy, float angry, float tired, int oy) {
  int W = (int)w;
  int H = max(6, (int)h);
  if (W < 4) return;
  int r = min(18, min(H, W) / 2);
  int x = (int)(cx - W / 2.0);
  int y = (int)(cy - H / 2.0);

  eye->fillRoundRect(x - 9, y - 9 - oy, W + 18, H + 18, r + 9, g2);
  eye->fillRoundRect(x - 4, y - 4 - oy, W + 8,  H + 8,  r + 4, g1);
  eye->fillRoundRect(x, y - oy, W, H, r, col);

  if (H > 26) {
    int gw = (int)(W * 0.22), gh = (int)(H * 0.18);
    int gx = isLeft ? x + (int)(W * 0.16) : x + W - (int)(W * 0.16) - gw;
    eye->fillRoundRect(gx, y + (int)(H * 0.12) - oy, gw, gh, min(gw, gh) / 2, gl);
  }

  if (angry > 0.02) {
    int d = (int)(H * 0.5 * angry);
    if (isLeft) eye->fillTriangle(x - 12, y - 12 - oy, x + W + 12, y - 12 - oy, x + W + 12, y + d - oy, 0x0000);
    else        eye->fillTriangle(x - 12, y - 12 - oy, x + W + 12, y - 12 - oy, x - 12,     y + d - oy, 0x0000);
  }
  if (tired > 0.02) {
    int d = (int)(H * 0.55 * tired);
    if (isLeft) eye->fillTriangle(x - 12, y - 12 - oy, x + W + 12, y - 12 - oy, x - 12,     y + d - oy, 0x0000);
    else        eye->fillTriangle(x - 12, y - 12 - oy, x + W + 12, y - 12 - oy, x + W + 12, y + d - oy, 0x0000);
  }
  if (happy > 0.02) {
    fillEllipse(eye, (int)cx, y + H + 6 - oy, (int)(W * 0.7), (int)(H * 0.55 * happy) + 6, 0x0000);
  }
}

void drawEye() {
  unsigned long now = millis();
  bool icy = (fx == FX_SNOW);
  uint16_t col = icy ? ICE       : irisMain;
  uint16_t g1  = icy ? ICE_G1    : glow1;
  uint16_t g2  = icy ? ICE_G2    : glow2;
  uint16_t gl  = icy ? ICE_GLINT : glint;

  float t = (fx != FX_NONE && fxDur) ? (now - fxStart) / (float)fxDur : 0;
  float eyeK = 1, popK = 0;
  bool popFx = (fx == FX_LIKE || fx == FX_LOVE || fx == FX_DIZZY || fx == FX_STAR || fx == FX_PUPPY);
  if (popFx) popTimeline(t, eyeK, popK);

  float stretch = fminf(fabsf(velS) * 0.035, 0.18);
  float baseW = 62 * scaleA;
  float W = baseW * eyeK * (1 + stretch);
  float H = 80 * scaleA * openA * eyeK * (1 - stretch * 0.6);
  float gap = 22;
  float lx = lookX * 0.6 + jitterX;
  float ly = lookY * 0.5 + jitterY;
  float bob = (mood == ASLEEP) ? 0 : sin(now / 650.0) * 1.5;
  float wob = (fx == FX_DIZZY) ? sin(now / 110.0) * 9 * popK : 0;

  float bounce = 0;
  if (fx == FX_PARTY) bounce = -fabsf(sin(now / 140.0)) * 10;
  if (fx == FX_LAUGH) bounce = -fabsf(sin(now / 85.0)) * 9;

  float cxL = 120 - (baseW / 2 + gap / 2) + lx + wob;
  float cxR = 120 + (baseW / 2 + gap / 2) + lx + wob;
  float cy  = 120 + ly + bob + eyeShiftY + bounce;

  // Per-eye tweaks
  float oL = 1, oR = 1, sL = 1, sR = 1;
  float tL = tiredA, tR = tiredA;
  float dxL = 0, dyL = 0, dxR = 0, dyR = 0;
  switch (fx) {
    case FX_KISS:  if (t > 0.1 && t < 0.85) oL = 0.08; break;          // wink
    case FX_SMIRK: oL = 0.5; tL = fmaxf(tiredA, 0.8); break;
    case FX_SILLY: {
      float s = sin(now / 260.0);
      sL = 1 + 0.28 * s; sR = 1 - 0.28 * s;
      dyL = sin(now / 180.0) * 4; dyR = -dyL;
      break;
    }
    case FX_CRAZY:
      if (t < 0.7) {
        float w = now / 110.0;
        dxL = cos(w) * 14;  dyL = sin(w) * 14;
        dxR = cos(-w) * 14; dyR = sin(-w) * 14;
      } else {
        dxL = dxR = random(-6, 7);
      }
      break;
    default: break;
  }

  float pk = lookX / 42.0;
  float hL = H * (1 - 0.07 * pk) * oL * sL;
  float hR = H * (1 + 0.07 * pk) * oR * sR;
  float wL = W * sL, wR = W * sR;
  if (mood == CURIOUS) {
    hL *= 1 + 0.25 * fmaxf(0, -lookX / 40.0);
    hR *= 1 + 0.25 * fmaxf(0,  lookX / 40.0);
  }

  float wig   = sin(now / 90.0) * 3 * (popK > 0.9 ? 1 : 0);
  float pulse = 1 + 0.08 * sin(now / 140.0);
  float rot   = now / 120.0;

  for (int band = 0; band < 2; band++) {
    int oy = band * 120;
    eye->fillScreen(0x0000);

    // Behind the eyes
    if (fx == FX_RAINBOW)  drawRainbow(t, oy);
    if (fx == FX_SUNSHINE) drawSun(t, oy);
    if (fx == FX_FOCUS)    drawFocusRings(oy);
    if (fx == FX_HUG)      drawHugArms(t, oy);

    // The eyes
    if (eyeK > 0.05) {
      drawRoboEye(cxL + dxL, cy + dyL, wL, hL, true,  col, g1, g2, gl, happyA, angryA, tL, oy);
      drawRoboEye(cxR + dxR, cy + dyR, wR, hR, false, col, g1, g2, gl, happyA, angryA, tR, oy);
    }

    // Pop-in replacements
    if (popK > 0.02) {
      switch (fx) {
        case FX_LIKE:
          drawThumb(cxL, 128 + wig, 1.25 * popK, false, oy);
          drawThumb(cxR, 128 - wig, 1.25 * popK, true, oy);
          break;
        case FX_LOVE:
          drawHeartEye(cxL, 118, 28 * popK * pulse, oy);
          drawHeartEye(cxR, 118, 28 * popK * pulse, oy);
          break;
        case FX_DIZZY:
          drawSpiral(cxL, 120, popK, rot, oy);
          drawSpiral(cxR, 120, popK, rot, oy);
          break;
        case FX_STAR:
          drawStarEye(cxL, 120, popK, oy);
          drawStarEye(cxR, 120, popK, oy);
          for (int i = 0; i < 5; i++) {
            const int sx[5] = { 40, 200, 120, 55, 185 };
            const int sy[5] = { 80, 70, 40, 175, 180 };
            if (((now / 160) + i) % 3 != 0) drawSparkle(sx[i], sy[i], 5, GOLD, oy);
          }
          break;
        case FX_PUPPY:
          drawPuppyEye(cxL, 122, popK, oy);
          drawPuppyEye(cxR, 122, popK, oy);
          break;
        default: break;
      }
    }

    // In front of the eyes
    if (shyA > 0.05)                   drawBlush(cxL, cxR, cy + 46, shyA, oy);
    if (mood == ASLEEP && openA < 0.2) drawZzz(oy);
    if (fx == FX_KISS)    drawKissHeart(t, oy);
    if (fx == FX_THUNDER) drawThunder(t, oy);
    if (fx == FX_PING)    drawBell(t, oy);
    if (fx == FX_COFFEE)  drawCoffee(t, oy);
    if (fx == FX_WAVE)    drawWave(oy);
    if (fx == FX_PARTY && t > 0.1 && t < 0.92)
      canvasCenter("YAY!", &FreeSansBold18pt7b, 120, (int)(44 + bounce * 0.5), GOLD, oy);

    drawParticles(oy);
    pushBand(oy);
  }
}

void drawStatus() {
  const GFXfont* font = &FreeMonoBold9pt7b;     // small monospace
  std::vector<String> lines = wrapText(stLabel, font, 176);
  if (lines.size() > 7) { lines.resize(7); lines.back() += "..."; }

  int lh = font->yAdvance;                      // line height
  int blockH = lines.size() * lh;
  int top = 120 - blockH / 2;

  for (int band = 0; band < 2; band++) {
    int oy = band * 120;
    eye->fillScreen(0x0000);
    for (size_t i = 0; i < lines.size(); i++) {
      canvasCenter(lines[i], font, 120, top + i * lh + lh / 2, stColor, oy);
    }
    pushBand(oy);
  }
}

// ============================================================
//  Web dashboard
// ============================================================
const char PAGE[] PROGMEM = R"HTML(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<meta name="apple-mobile-web-app-capable" content="yes">
<title>Mochi</title>
<style>
 *{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
 body{font-family:system-ui,sans-serif;background:#0e0e10;color:#eee;max-width:440px;margin:0 auto;padding:20px 16px 40px}
 h2{margin:4px 0 4px;font-weight:600}
 #now{font-size:13px;color:#888;margin-bottom:16px}
 .lbl{font-size:12px;color:#888;margin:22px 0 8px;letter-spacing:.06em}
 .seg{display:grid;grid-template-columns:repeat(2,1fr);background:#1c1c20;border-radius:14px;padding:4px;gap:4px}
 .seg button{background:transparent;padding:12px 2px;font-size:15px}
 .seg button.on{background:#00c2d1;color:#000;font-weight:600}
 .grid{display:grid;grid-template-columns:repeat(3,1fr);gap:10px}
 button{padding:15px 6px;border:0;border-radius:14px;background:#1c1c20;color:#eee;font-size:15px}
 button:active{background:#2e2e35;transform:scale(.97)}
 .fx{padding:14px 4px;font-size:13px}
 .fx b{display:block;font-size:26px;margin-bottom:4px;font-weight:400}
 .row{display:flex;gap:10px}
 input[type=text]{flex:1;min-width:0;padding:14px;border:1px solid #2a2a30;border-radius:14px;background:#1c1c20;color:#eee;font-size:16px}
 input[type=color]{width:56px;height:52px;border:0;border-radius:14px;background:#1c1c20;padding:6px}
 #iris{width:100%}
 .go{background:#00c2d1;color:#000;font-weight:600;padding:15px 18px}
 .pad{display:grid;grid-template-columns:repeat(3,64px);gap:8px;justify-content:center}
 .pad button{height:64px;font-size:20px}
 .err{color:#f07878;font-size:13px;margin-top:6px;min-height:16px}
</style></head><body>
<h2>Mochi</h2>
<div id="now"></div>

<div class="seg">
 <button data-m="eye" onclick="setMode('eye')">Eyes</button>
 <button data-m="status" onclick="setMode('status')">Status</button>
</div>

<div class="lbl">STATUS MESSAGE</div>
<div class="row">
 <input type="text" id="msg" maxlength="60" placeholder="Back in 10 min" oninput="document.getElementById('merr').textContent=''">
 <input type="color" id="mc" value="#%STCOLOR%">
 <button class="go" onclick="custom()">Show</button>
</div>
<div class="err" id="merr"></div>

<div id="fx"></div>

<div class="lbl">LOOK</div>
<div class="pad">
 <span></span><button onclick="go('up')">&#8593;</button><span></span>
 <button onclick="go('left')">&#8592;</button><button onclick="go('center')">&#9679;</button><button onclick="go('right')">&#8594;</button>
 <span></span><button onclick="go('down')">&#8595;</button><span></span>
</div>

<div class="lbl">EYE COLOUR</div>
<input type="color" id="iris" value="#%COLOR%" onchange="req('/color?hex='+this.value.slice(1))">

<script>
const GROUPS=[
 ['CLASSIC',[['like','&#128077;','Like'],['love','&#128525;','Love'],['bubbles','&#129707;','Bubbles'],
             ['rainbow','&#127752;','Rainbow'],['confetti','&#127881;','Confetti'],['dizzy','&#128565;','Dizzy']]],
 ['CELEBRATE',[['fireworks','&#127878;','Fireworks'],['star','&#129321;','Star eyes'],['party','&#129395;','Party']]],
 ['LOVE & KINDNESS',[['kiss','&#128536;','Kiss'],['hug','&#129303;','Hug'],['puppy','&#129402;','Puppy eyes']]],
 ['FUNNY',[['laugh','&#128514;','Laugh'],['eyeroll','&#128580;','Eye roll'],['silly','&#128540;','Silly'],
           ['crazy','&#129322;','Crazy'],['smirk','&#128527;','Smirk']]],
 ['WEATHER',[['rain','&#127783;','Rain'],['snow','&#10052;&#65039;','Snow'],['sunshine','&#9728;&#65039;','Sunshine'],
             ['thunder','&#9889;','Thunder']]],
 ['WORK DAY',[['coffee','&#9749;','Coffee'],['focus','&#127919;','Focus'],['ping','&#128276;','Ping'],
              ['wave','&#128075;','Wave']]]
];

let html='';
for(const [name,items] of GROUPS){
  html+='<div class="lbl">'+name+'</div><div class="grid">';
  for(const [k,e,l] of items) html+='<button class="fx" onclick="go(\''+k+'\')"><b>'+e+'</b>'+l+'</button>';
  html+='</div>';
}
document.getElementById('fx').innerHTML=html;

let S={mode:'%MODE%',status:'%STATUS%'};

async function req(u){
  if(navigator.vibrate)navigator.vibrate(15);
  for(let i=0;i<3;i++){
    try{
      const c=new AbortController();
      const t=setTimeout(()=>c.abort(),800);
      const r=await fetch(u,{signal:c.signal});
      clearTimeout(t);
      if(r.ok){ setTimeout(poll,150); return; }
    }catch(e){}
  }
}

function ui(){
  document.querySelectorAll('.seg button').forEach(b=>b.classList.toggle('on',b.dataset.m==S.mode));
  document.getElementById('now').textContent='Showing: '+(S.mode=='status'?'Status':'Eyes')+'  ·  Message: '+S.status;
}

async function poll(){
  try{
    const c=new AbortController();
    setTimeout(()=>c.abort(),900);
    const r=await fetch('/state',{signal:c.signal});
    S=await r.json();
    ui();
  }catch(e){}
}

function setMode(m){ S.mode=m; ui(); req('/mode?m='+m); }

function custom(){
  const t=document.getElementById('msg').value.trim();
  if(!t){ document.getElementById('merr').textContent='Type a message first'; return; }
  S.status=t; S.mode='status'; ui();
  req('/status?text='+encodeURIComponent(t)+'&hex='+document.getElementById('mc').value.slice(1));
}

function go(a){ S.mode='eye'; ui(); req('/do?a='+a); }

ui();
poll();
setInterval(poll,3000);
</script>
</body></html>
)HTML";

String htmlEscape(String s) {
  s.replace("&", "&amp;"); s.replace("<", "&lt;");
  s.replace(">", "&gt;");  s.replace("'", "\\'"); s.replace("\"", "&quot;");
  return s;
}

String jsonEscape(String s) {
  s.replace("\\", "\\\\");
  s.replace("\"", "\\\"");
  return s;
}

void handleRoot() {
  String html = FPSTR(PAGE);
  html.replace("%COLOR%", irisHex);
  html.replace("%STCOLOR%", stHex);
  html.replace("%MODE%", modeName());
  html.replace("%STATUS%", htmlEscape(stLabel));
  server.send(200, "text/html; charset=utf-8", html);
}

void handleState() {
  String json = "{\"mode\":\"" + modeName() + "\",\"status\":\"" + jsonEscape(stLabel) + "\"}";
  server.send(200, "application/json", json);
}

void handleDo() {
  handleCommand(server.arg("a"));
  server.send(200, "text/plain", "OK");
}

void handleColor() {
  if (server.hasArg("hex") && server.arg("hex").length() == 6) {
    setIrisColor(server.arg("hex"));
    prefs.putString("iris", irisHex);
  }
  server.send(200, "text/plain", "OK");
}

void handleStatus() {
  if (server.hasArg("text")) {
    String t = server.arg("text");
    t.trim();
    if (t.length() > 60) t = t.substring(0, 60);
    String hex = (server.hasArg("hex") && server.arg("hex").length() == 6) ? server.arg("hex") : String("ffffff");
    if (t.length()) setStatus(t, hex);
  }
  server.send(200, "text/plain", "OK");
}

void handleMode() {
  String m = server.arg("m");
  if      (m == "eye")    setMode(MODE_EYE);
  else if (m == "status") setMode(MODE_STATUS);
  lastAction = millis();
  if (mood == ASLEEP) { autoSlept = false; setMood(SURPRISED, 500, NORMAL); }
  server.send(200, "text/plain", "OK");
}

// ============================================================
//  Wi-Fi
// ============================================================
void connectWiFi() {
  tft.fillScreen(0x0000);
  centerText("Connecting to", 100, 1, 0x8410);
  centerText(WIFI_SSID, 125, 2, 0xFFFF);

  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);          // SuperMini Wi-Fi fix
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(250);

  if (WiFi.status() == WL_CONNECTED) {
    ipText = WiFi.localIP().toString();
    wifiText = String("on ") + WIFI_SSID;
    configTime(19800, 0, "pool.ntp.org", "time.google.com");   // India time
  } else {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
    ipText = WiFi.softAPIP().toString();
    wifiText = String("Join ") + AP_SSID;
  }

  MDNS.begin("mochi");
}

void showConnectInfo() {
  tft.fillScreen(0x0000);
  centerText("Open in Chrome", 80, 1, 0x8410);
  centerText("http://", 105, 1, 0x8410);
  centerText(ipText, 125, 2, 0x07FF);
  centerText(wifiText, 155, 1, 0x8410);
  delay(8000);
}

// ============================================================
//  Setup / Loop
// ============================================================
void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);

  SPI.begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
  tft.begin(SPI_SPEED);
  tft.setRotation(0);
  tft.setTextWrap(false);
  tft.fillScreen(0x0000);
  centerText("Hi, I'm Mochi!", 120, 2, 0xFFFF);

  GREY       = tft.color565(140, 140, 150);
  BUBBLE_C   = tft.color565(170, 230, 255);
  PINK       = tft.color565(255, 70, 150);
  PINK_G1    = tft.color565(82, 22, 48);
  PINK_G2    = tft.color565(33, 9, 19);
  PINK_GLINT = tft.color565(255, 190, 215);
  BLUSH      = tft.color565(200, 60, 110);
  BLUSH_L    = tft.color565(255, 150, 185);
  TEAR       = tft.color565(100, 180, 255);
  GOLD       = tft.color565(255, 205, 60);
  GOLD_G1    = tft.color565(82, 66, 19);
  GOLD_G2    = tft.color565(33, 26, 8);
  CLOUD      = tft.color565(110, 112, 128);
  BROWN      = tft.color565(150, 95, 60);
  BROWN_D    = tft.color565(85, 52, 30);
  BROWN_L    = tft.color565(190, 140, 100);
  STEAM      = tft.color565(120, 120, 130);
  ICE        = tft.color565(170, 220, 255);
  ICE_G1     = tft.color565(54, 70, 82);
  ICE_G2     = tft.color565(22, 29, 33);
  ICE_GLINT  = tft.color565(230, 248, 255);

  RAINBOW[0] = tft.color565(235, 60, 60);
  RAINBOW[1] = tft.color565(245, 150, 40);
  RAINBOW[2] = tft.color565(240, 210, 50);
  RAINBOW[3] = tft.color565(60, 200, 110);
  RAINBOW[4] = tft.color565(40, 150, 230);
  RAINBOW[5] = tft.color565(150, 90, 220);

  prefs.begin("mochi", false);
  setIrisColor(prefs.getString("iris", "00e5ff"));
  stLabel = prefs.getString("stLabel", "Hello!");
  stHex   = prefs.getString("stHex", "00c2d1");
  stColor = hexTo565(stHex);
  displayMode = (prefs.getUChar("mode", MODE_EYE) == MODE_STATUS) ? MODE_STATUS : MODE_EYE;

  clearParts();

  eye = new GFXcanvas16(240, 120);
  if (!eye->getBuffer()) {
    tft.fillScreen(0x0000);
    centerText("Not enough memory", 120, 1, 0xF800);
    while (true) delay(1000);
  }
  eye->setTextWrap(false);

  connectWiFi();
  server.on("/", HTTP_GET, handleRoot);
  server.on("/state", HTTP_GET, handleState);
  server.on("/do", HTTP_GET, handleDo);
  server.on("/color", HTTP_GET, handleColor);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/mode", HTTP_GET, handleMode);
  server.begin();

  showConnectInfo();
  showOverlay(ipText, 10000);

  stSince = time(nullptr);
  stSinceMs = millis();

  randomSeed(esp_random());
  lastAction = millis();
  lastFrame = millis();
}

void loop() {
  server.handleClient();
  unsigned long now = millis();
  float dt = (now - lastFrame) / 1000.0;
  if (dt > 0.2) dt = 0.2;
  lastFrame = now;

  if (now > overlayUntil) digitalWrite(LED_PIN, HIGH);

  if (stSince < 1700000000 && time(nullptr) > 1700000000) {
    stSince = time(nullptr) - (now - stSinceMs) / 1000;
  }

  updateEye(now);
  updateEffects(now, dt);

  if (displayMode == MODE_STATUS) drawStatus();
  else                            drawEye();

  delay(1);
}
