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

// ---- Your Pixel hotspot ----
const char* WIFI_SSID = "Your_hotspot_name";
const char* WIFI_PASS = "Your_hotspot_password";

// ---- Fallback: own hotspot if your phone's isn't found ----
const char* AP_SSID = "Eye-Display";
const char* AP_PASS = "12345678";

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
enum DisplayMode { MODE_EYE, MODE_STATUS, MODE_MIX };
DisplayMode displayMode = MODE_EYE;
bool mixShowingStatus = false;
unsigned long mixSwitchAt = 0;

// ================= Status =================
struct Preset { const char* key; const char* label; const char* hex; };
const Preset PRESETS[] = {
  {"working",   "Working",        "239bcd"},
  {"available", "Available",      "3cc86e"},
  {"busy",      "Busy",           "eb503c"},
  {"meeting",   "In a meeting",   "b446dc"},
  {"lunch",     "Lunch",          "f59628"},
  {"break",     "On a break",     "f0c828"},
  {"away",      "Away",           "8c8c96"},
  {"dnd",       "Do not disturb", "c81e3c"},
};
const int PRESET_COUNT = sizeof(PRESETS) / sizeof(PRESETS[0]);

String stLabel = "Working";
String stHex = "239bcd";
uint16_t stColor;
time_t stSince = 0;
unsigned long stSinceMs = 0;
float orbit = 0;

// ================= Eye =================
enum Mood { NORMAL, SURPRISED, HAPPY, SLEEPY, ANGRY, CURIOUS };
Mood mood = NORMAL, nextMood = NORMAL;
unsigned long moodUntil = 0;

float lookX = 0, lookY = 0, targetX = 0, targetY = 0;
float topLid = -10, botLid = 250, pupilR = 24;
float curSpeed = 0.35;
float jitterX = 0, jitterY = 0;
int blinkPhase = 0, pendingBlinks = 0;

unsigned long nextBlink = 0, nextJitter = 0, lastAction = 0;
unsigned long lookHoldUntil = 0, stepUntil = 0;

struct Step { float x, y; uint16_t hold; float speed; };
Step queue[12];
int qLen = 0, qPos = 0;

uint16_t LID, SCLERA, SCLERA_EDGE, IRIS_RING, IRIS_RED, IRIS_RED_D, GREY;
uint16_t irisMain, irisDark;
String irisHex = "239bcd";

String ipText, wifiText;
String overlayText = "";
unsigned long overlayUntil = 0;

// ================= Helpers =================
uint16_t hexTo565(const String& hex, float k = 1.0) {
  long v = strtol(hex.c_str(), NULL, 16);
  uint8_t r = (v >> 16) & 0xFF, g = (v >> 8) & 0xFF, b = v & 0xFF;
  return tft.color565(r * k, g * k, b * k);
}

void fillEllipse(GFXcanvas16* c, int cx, int cy, int rx, int ry, uint16_t color) {
  for (int dy = -ry; dy <= ry; dy++) {
    float f = 1.0 - (float)(dy * dy) / (ry * ry);
    int dx = (int)(rx * sqrt(f));
    c->drawFastHLine(cx - dx, cy + dy, 2 * dx + 1, color);
  }
}

// Text straight on the screen (boot screens)
void centerText(const String& s, int y, uint8_t size, uint16_t color) {
  int16_t x1, y1; uint16_t w, h;
  tft.setFont(NULL);
  tft.setTextSize(size);
  tft.getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  tft.setTextColor(color);
  tft.setCursor(120 - w / 2, y - h / 2);
  tft.print(s);
}

// Text on the frame buffer, centred on (cx, cy), shifted by the band offset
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

// ================= Mode + status logic =================
void setMode(DisplayMode m) {
  displayMode = m;
  prefs.putUChar("mode", (uint8_t)m);
  if (m == MODE_MIX) {
    mixShowingStatus = false;
    mixSwitchAt = millis() + 15000;
  }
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

  if (displayMode == MODE_EYE) setMode(MODE_STATUS);
  if (displayMode == MODE_MIX) {                  // show it right away
    mixShowingStatus = true;
    mixSwitchAt = millis() + 8000;
  }
}

String statusSubtitle() {
  if (stSince > 1700000000) {                     // real clock time is known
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

// ================= Eye logic =================
void setMood(Mood m, unsigned long ms = 0, Mood after = NORMAL) {
  mood = m;
  moodUntil = ms ? millis() + ms : 0;
  nextMood = after;
}

void moodTargets(float &top, float &bot, float &pupil) {
  switch (mood) {
    case SURPRISED: top = -45; bot = 285; pupil = 12; break;
    case HAPPY:     top = -10; bot = 150; pupil = 26; break;
    case SLEEPY:    top =  95; bot = 245; pupil = 28; break;
    case ANGRY:     top =  35; bot = 230; pupil = 16; break;
    case CURIOUS:   top =  40; bot = 205; pupil = 20; break;
    default:        top = -10; bot = 250; pupil = 24; break;
  }
}

void setIrisColor(const String& hex) {
  irisMain = hexTo565(hex);
  irisDark = hexTo565(hex, 0.55);
  irisHex = hex;
}

void handleCommand(String a) {
  a.trim();
  a.toLowerCase();
  unsigned long now = millis();
  lastAction = now;

  // Any eye command brings the eye on screen
  if (displayMode == MODE_STATUS) setMode(MODE_EYE);
  if (displayMode == MODE_MIX) { mixShowingStatus = false; mixSwitchAt = now + 15000; }

  showOverlay(a, 1500);
  digitalWrite(LED_PIN, LOW);

  if      (a == "happy")     setMood(HAPPY, 3000);
  else if (a == "surprised") setMood(SURPRISED, 1500);
  else if (a == "angry")     setMood(ANGRY, 3000);
  else if (a == "curious")   setMood(CURIOUS, 3000);
  else if (a == "sleepy")    setMood(SLEEPY);
  else if (a == "normal")    setMood(NORMAL);
  else if (a == "poke")      setMood(SURPRISED, 450, HAPPY);
  else if (a == "blink")     blinkPhase = 1;
  else if (a == "ip")        showOverlay(ipText, 5000);
  else if (a == "left" || a == "right" || a == "up" || a == "down" || a == "center") {
    if (mood == SLEEPY) setMood(NORMAL);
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
  else if (r < 78) {                                     // eye roll
    for (int k = 0; k <= 8; k++) {
      float a = -PI / 2 + k * PI / 4;
      addStep(cos(a) * 38, sin(a) * 30, 70, 0.45);
    }
    addStep(0, 0, 500, 0.3);
  }
  else if (r < 90) {                                     // stare at you
    addStep(0, 0, random(2000, 5000), 0.3);
  }
  else {                                                 // spontaneous mood
    int m = random(3);
    if (m == 0)      setMood(HAPPY, 1500);
    else if (m == 1) setMood(SURPRISED, 600);
    else             setMood(CURIOUS, 2000);
    addStep(0, 0, 1500, 0.3);
  }
}

void updateEye(unsigned long now) {
  if (moodUntil && now > moodUntil) {
    if (nextMood == HAPPY) setMood(HAPPY, 2000, NORMAL);
    else                   setMood(nextMood);
  }

  if (mood == NORMAL && now - lastAction > 60000) setMood(SLEEPY);

  bool idle = (mood == NORMAL || mood == SLEEPY);
  if (idle && now > lookHoldUntil && now > stepUntil) {
    if (qPos >= qLen) pickBehavior();
    Step s = queue[qPos++];
    float dist = hypot(s.x - targetX, s.y - targetY);
    targetX = s.x;
    targetY = s.y;
    curSpeed = s.speed;
    stepUntil = now + s.hold;
    if (dist > 40 && blinkPhase == 0 && random(100) < 30) blinkPhase = 1;
  }
  if (!idle) { targetX = 0; targetY = 0; }

  if (now > nextJitter) {
    jitterX = random(-15, 16) / 10.0;
    jitterY = random(-15, 16) / 10.0;
    nextJitter = now + random(80, 300);
  }

  if (blinkPhase == 0 && mood != SURPRISED && now > nextBlink) {
    blinkPhase = 1;
    if (random(100) < 20) pendingBlinks = 1;
    nextBlink = now + (mood == SLEEPY ? random(1500, 3500) : random(2000, 6000));
  }

  float tTop, tBot, tPupil;
  moodTargets(tTop, tBot, tPupil);
  tPupil += sin(now / 900.0) * 1.5;
  if (blinkPhase == 1) { tTop = 122; tBot = 118; }

  float lookSpeed = idle ? curSpeed : 0.35;
  float lidSpeed  = blinkPhase ? 0.55 : 0.25;
  lookX  += (targetX - lookX) * lookSpeed;
  lookY  += (targetY - lookY) * lookSpeed;
  topLid += (tTop - topLid) * lidSpeed;
  botLid += (tBot - botLid) * lidSpeed;
  pupilR += (tPupil - pupilR) * 0.2;

  if (blinkPhase == 1 && topLid > 110) {
    blinkPhase = 2;
  } else if (blinkPhase == 2 && fabs(topLid - tTop) < 4) {
    blinkPhase = 0;
    if (pendingBlinks > 0) { pendingBlinks--; blinkPhase = 1; }
  }
}

// ================= Drawing =================
void drawOverlay(int oy) {
  if (millis() >= overlayUntil) return;
  int16_t x1, y1; uint16_t w, h;
  eye->setFont(NULL);
  eye->setTextSize(2);
  eye->getTextBounds(overlayText, 0, 0, &x1, &y1, &w, &h);
  eye->fillRoundRect(120 - w / 2 - 6, 196 - oy, w + 12, h + 8, 6, 0x0000);
  eye->setTextColor(0x07E0);
  eye->setCursor(120 - w / 2, 200 - oy);
  eye->print(overlayText);
}

void drawEye() {
  int ex = 120 + (int)(lookX + jitterX);
  int ey = 120 + (int)(lookY + jitterY);
  bool angry = (mood == ANGRY);
  int t = (int)topLid;
  int b = (int)botLid;

  for (int band = 0; band < 2; band++) {
    int oy = band * 120;

    eye->fillScreen(LID);
    eye->fillCircle(120, 120 - oy, 118, SCLERA_EDGE);
    eye->fillCircle(120, 120 - oy, 108, SCLERA);

    eye->fillCircle(ex, ey - oy, 62, IRIS_RING);
    eye->fillCircle(ex, ey - oy, 56, angry ? IRIS_RED : irisMain);
    eye->fillCircle(ex, ey - oy, (int)pupilR + 10, angry ? IRIS_RED_D : irisDark);
    eye->fillCircle(ex, ey - oy, (int)pupilR, 0x0000);
    eye->fillCircle(ex - 20, ey - 22 - oy, 10, 0xFFFF);
    eye->fillCircle(ex + 14, ey + 16 - oy, 4, 0xFFFF);

    if (t > 0) eye->fillRect(0, -oy, 240, t, LID);
    fillEllipse(eye, 120, t - oy, 150, 28, LID);
    if (angry) eye->fillTriangle(0, -oy, 240, -oy, 0, t + 90 - oy, LID);

    if (b < 240) eye->fillRect(0, b - oy, 240, 240 - b, LID);
    fillEllipse(eye, 120, b - oy, 150, 22, LID);

    drawOverlay(oy);

    tft.drawRGBBitmap(0, oy, eye->getBuffer(), 240, 120);
    server.handleClient();                        // check for taps between halves
  }
}

void drawStatus() {
  // Pick the biggest font that fits the circle
  const GFXfont* fonts[3] = { &FreeSansBold18pt7b, &FreeSansBold12pt7b, &FreeSans9pt7b };
  const size_t maxLines[3] = { 2, 3, 4 };
  const int maxW[3] = { 180, 185, 190 };
  const GFXfont* font = fonts[2];
  std::vector<String> lines;
  for (int i = 0; i < 3; i++) {
    lines = wrapText(stLabel, fonts[i], maxW[i]);
    font = fonts[i];
    if (lines.size() <= maxLines[i]) break;
  }
  if (lines.size() > 4) { lines.resize(4); lines.back() += "..."; }

  int lh = font->yAdvance;
  int blockH = lines.size() * lh;
  int top = 118 - blockH / 2;
  String sub = statusSubtitle();

  orbit += 0.035;
  if (orbit > TWO_PI) orbit -= TWO_PI;
  int dx = 120 + (int)(cos(orbit) * 114.5);
  int dy = 120 + (int)(sin(orbit) * 114.5);

  for (int band = 0; band < 2; band++) {
    int oy = band * 120;

    eye->fillScreen(0x0000);
    eye->fillCircle(120, 120 - oy, 119, stColor);           // coloured ring
    eye->fillCircle(120, 120 - oy, 110, 0x0000);
    eye->fillCircle(dx, dy - oy, 4, 0xFFFF);                // orbiting dot

    canvasCenter("STATUS", &FreeSans9pt7b, 120, 58, stColor, oy);

    for (size_t i = 0; i < lines.size(); i++) {
      canvasCenter(lines[i], font, 120, top + i * lh + lh / 2, 0xFFFF, oy);
    }

    canvasCenter(sub, &FreeSans9pt7b, 120, top + blockH + 18, GREY, oy);

    drawOverlay(oy);

    tft.drawRGBBitmap(0, oy, eye->getBuffer(), 240, 120);
    server.handleClient();
  }
}

// ================= Web dashboard =================
const char PAGE[] PROGMEM = R"HTML(
<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<meta name="apple-mobile-web-app-capable" content="yes">
<title>Eye</title>
<style>
 *{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
 body{font-family:system-ui,sans-serif;background:#0e0e10;color:#eee;max-width:440px;margin:0 auto;padding:20px 16px 40px}
 h2{margin:4px 0 4px;font-weight:600}
 #now{font-size:13px;color:#888;margin-bottom:16px}
 .lbl{font-size:12px;color:#888;margin:22px 0 8px;letter-spacing:.06em}
 .seg{display:grid;grid-template-columns:repeat(3,1fr);background:#1c1c20;border-radius:14px;padding:4px;gap:4px}
 .seg button{background:transparent;padding:12px 4px}
 .seg button.on{background:#00c2d1;color:#000;font-weight:600}
 .grid{display:grid;grid-template-columns:repeat(3,1fr);gap:10px}
 .grid2{display:grid;grid-template-columns:repeat(2,1fr);gap:10px}
 button{padding:15px 6px;border:0;border-radius:14px;background:#1c1c20;color:#eee;font-size:15px}
 button:active{background:#2e2e35;transform:scale(.97)}
 .st{text-align:left;padding:15px 14px}
 .st i{display:inline-block;width:10px;height:10px;border-radius:50%;margin-right:10px}
 .row{display:flex;gap:10px}
 input[type=text]{flex:1;padding:14px;border:1px solid #2a2a30;border-radius:14px;background:#1c1c20;color:#eee;font-size:16px}
 input[type=color]{width:56px;height:52px;border:0;border-radius:14px;background:#1c1c20;padding:6px}
 #iris{width:100%}
 .go{background:#00c2d1;color:#000;font-weight:600;padding:15px 18px}
 .poke{grid-column:span 2;background:#2a2a30}
 .pad{display:grid;grid-template-columns:repeat(3,64px);gap:8px;justify-content:center}
 .pad button{height:64px;font-size:20px}
 #err{color:#f07878;font-size:13px;margin-top:6px;min-height:16px}
</style></head><body>
<h2>Eye dashboard</h2>
<div id="now"></div>

<div class="seg">
 <button data-m="eye" onclick="setMode('eye')">Eye</button>
 <button data-m="status" onclick="setMode('status')">Status</button>
 <button data-m="mix" onclick="setMode('mix')">Mix</button>
</div>

<div class="lbl">STATUS</div>
<div class="grid2">
 <button class="st" onclick="st('working','Working')"><i style="background:#239bcd"></i>Working</button>
 <button class="st" onclick="st('available','Available')"><i style="background:#3cc86e"></i>Available</button>
 <button class="st" onclick="st('busy','Busy')"><i style="background:#eb503c"></i>Busy</button>
 <button class="st" onclick="st('meeting','In a meeting')"><i style="background:#b446dc"></i>In a meeting</button>
 <button class="st" onclick="st('lunch','Lunch')"><i style="background:#f59628"></i>Lunch</button>
 <button class="st" onclick="st('break','On a break')"><i style="background:#f0c828"></i>On a break</button>
 <button class="st" onclick="st('away','Away')"><i style="background:#8c8c96"></i>Away</button>
 <button class="st" onclick="st('dnd','Do not disturb')"><i style="background:#c81e3c"></i>Do not disturb</button>
</div>

<div class="lbl">CUSTOM MESSAGE</div>
<div class="row">
 <input type="text" id="msg" maxlength="60" placeholder="Back in 10 min" oninput="document.getElementById('err').textContent=''">
 <input type="color" id="mc" value="#00c2d1">
 <button class="go" onclick="custom()">Show</button>
</div>
<div id="err"></div>

<div class="lbl">EYE MOOD</div>
<div class="grid">
 <button onclick="go('happy')">Happy</button>
 <button onclick="go('surprised')">Surprised</button>
 <button onclick="go('angry')">Angry</button>
 <button onclick="go('sleepy')">Sleepy</button>
 <button onclick="go('curious')">Curious</button>
 <button onclick="go('normal')">Normal</button>
 <button onclick="go('blink')">Blink</button>
 <button class="poke" onclick="go('poke')">Poke it</button>
</div>

<div class="lbl">EYE LOOK</div>
<div class="pad">
 <span></span><button onclick="go('up')">&#8593;</button><span></span>
 <button onclick="go('left')">&#8592;</button><button onclick="go('center')">&#9679;</button><button onclick="go('right')">&#8594;</button>
 <span></span><button onclick="go('down')">&#8595;</button><span></span>
</div>

<div class="lbl">IRIS COLOUR</div>
<input type="color" id="iris" value="#%COLOR%" onchange="req('/color?hex='+this.value.slice(1))">

<script>
let mode='%MODE%', status='%STATUS%';

async function req(u){
  if(navigator.vibrate)navigator.vibrate(15);
  for(let i=0;i<3;i++){
    try{
      const c=new AbortController();
      const t=setTimeout(()=>c.abort(),800);
      const r=await fetch(u,{signal:c.signal});
      clearTimeout(t);
      if(r.ok)return;
    }catch(e){}
  }
}

function ui(){
  document.querySelectorAll('.seg button').forEach(b=>b.classList.toggle('on',b.dataset.m==mode));
  const names={eye:'Eye',status:'Status',mix:'Mix'};
  document.getElementById('now').textContent='Mode: '+names[mode]+'  ·  Status: '+status;
}

function setMode(m){ mode=m; ui(); req('/mode?m='+m); }

function st(key,label){
  status=label; if(mode=='eye')mode='status'; ui();
  req('/status?s='+key);
}

function custom(){
  const t=document.getElementById('msg').value.trim();
  if(!t){ document.getElementById('err').textContent='Type a message first'; return; }
  status=t; if(mode=='eye')mode='status'; ui();
  req('/status?text='+encodeURIComponent(t)+'&hex='+document.getElementById('mc').value.slice(1));
}

function go(a){
  if(mode=='status')mode='eye'; ui();
  req('/do?a='+a);
}

ui();
</script>
</body></html>
)HTML";

String modeName() {
  if (displayMode == MODE_STATUS) return "status";
  if (displayMode == MODE_MIX)    return "mix";
  return "eye";
}

String htmlEscape(String s) {
  s.replace("&", "&amp;"); s.replace("<", "&lt;");
  s.replace(">", "&gt;");  s.replace("'", "&#39;"); s.replace("\"", "&quot;");
  return s;
}

void handleRoot() {
  String html = FPSTR(PAGE);
  html.replace("%COLOR%", irisHex);
  html.replace("%MODE%", modeName());
  html.replace("%STATUS%", htmlEscape(stLabel));
  server.send(200, "text/html", html);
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
  if (server.hasArg("s")) {
    String k = server.arg("s");
    for (int i = 0; i < PRESET_COUNT; i++) {
      if (k == PRESETS[i].key) { setStatus(PRESETS[i].label, PRESETS[i].hex); break; }
    }
  } else if (server.hasArg("text")) {
    String t = server.arg("text");
    t.trim();
    if (t.length() > 60) t = t.substring(0, 60);
    String hex = server.hasArg("hex") && server.arg("hex").length() == 6 ? server.arg("hex") : "ffffff";
    if (t.length()) setStatus(t, hex);
  }
  server.send(200, "text/plain", "OK");
}

void handleMode() {
  String m = server.arg("m");
  if      (m == "eye")    setMode(MODE_EYE);
  else if (m == "status") setMode(MODE_STATUS);
  else if (m == "mix")    setMode(MODE_MIX);
  lastAction = millis();
  server.send(200, "text/plain", "OK");
}

// ================= Wi-Fi =================
void connectWiFi() {
  tft.fillScreen(0x0000);
  centerText("Connecting to", 100, 1, 0x8410);
  centerText(WIFI_SSID, 125, 2, 0xFFFF);

  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);             // SuperMini Wi-Fi fix
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);                           // instant response
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(250);

  if (WiFi.status() == WL_CONNECTED) {
    ipText = WiFi.localIP().toString();
    wifiText = String("on ") + WIFI_SSID;
    configTime(19800, 0, "pool.ntp.org", "time.google.com");   // India time (UTC+5:30)
  } else {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
    ipText = WiFi.softAPIP().toString();
    wifiText = String("Join ") + AP_SSID;
  }

  MDNS.begin("eye");                              // also try http://eye.local
}

void showConnectInfo() {
  tft.fillScreen(0x0000);
  centerText("Open in Chrome", 80, 1, 0x8410);
  centerText("http://", 105, 1, 0x8410);
  centerText(ipText, 125, 2, 0x07FF);
  centerText(wifiText, 155, 1, 0x8410);
  delay(8000);
}

// ================= Setup / Loop =================
void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);

  SPI.begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
  tft.begin(SPI_SPEED);
  tft.setRotation(0);
  tft.setTextWrap(false);
  tft.fillScreen(0x0000);
  centerText("Waking up...", 120, 2, 0xFFFF);

  LID         = tft.color565(18, 18, 22);
  SCLERA      = tft.color565(245, 244, 238);
  SCLERA_EDGE = tft.color565(195, 188, 182);
  IRIS_RING   = tft.color565(10, 35, 55);
  IRIS_RED    = tft.color565(225, 45, 40);
  IRIS_RED_D  = tft.color565(130, 20, 20);
  GREY        = tft.color565(140, 140, 150);

  prefs.begin("eye", false);
  setIrisColor(prefs.getString("iris", "239bcd"));
  stLabel = prefs.getString("stLabel", "Working");
  stHex   = prefs.getString("stHex", "239bcd");
  stColor = hexTo565(stHex);
  displayMode = (DisplayMode)prefs.getUChar("mode", MODE_EYE);

  eye = new GFXcanvas16(240, 120);
  if (!eye->getBuffer()) {
    tft.fillScreen(0x0000);
    centerText("Not enough memory", 120, 1, 0xF800);
    while (true) delay(1000);
  }
  eye->setTextWrap(false);

  connectWiFi();
  server.on("/", HTTP_GET, handleRoot);
  server.on("/do", HTTP_GET, handleDo);
  server.on("/color", HTTP_GET, handleColor);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/mode", HTTP_GET, handleMode);
  server.begin();

  showConnectInfo();
  showOverlay(ipText, 10000);                     // keep the IP visible for 10 s

  stSince = time(nullptr);
  stSinceMs = millis();
  mixSwitchAt = millis() + 15000;

  randomSeed(esp_random());
  lastAction = millis();
}

void loop() {
  server.handleClient();
  unsigned long now = millis();

  if (now > overlayUntil) digitalWrite(LED_PIN, HIGH);

  // Clock synced after the status was set? Use the real time for "since"
  if (stSince < 1700000000 && time(nullptr) > 1700000000) {
    stSince = time(nullptr) - (now - stSinceMs) / 1000;
  }

  // Mix mode: swap between eye and status
  if (displayMode == MODE_MIX && now > mixSwitchAt) {
    mixShowingStatus = !mixShowingStatus;
    mixSwitchAt = now + (mixShowingStatus ? 8000 : 15000);
  }

  updateEye(now);

  bool statusOnScreen = (displayMode == MODE_STATUS) ||
                        (displayMode == MODE_MIX && mixShowingStatus);
  if (statusOnScreen) drawStatus();
  else                drawEye();

  delay(1);
}
