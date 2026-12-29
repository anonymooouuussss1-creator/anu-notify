/*
  Anu Buddy - ESP32-C3 Super Mini + 0.96" SSD1306 OLED (I2C)
  Anu app (Bluetooth, Nordic UART) se control hota hai.

  NEW: NOTIF:App|text  -> phone ki app notification screen par (Anu Notify app se)
       APP:1/0         -> app notification alert on/off

  WIRING
    OLED SDA -> GPIO0
    OLED SCL -> GPIO1
    OLED VCC -> 3V3
    OLED GND -> GND
    TTP223 I/O -> GPIO4, VCC -> 3V3, GND -> GND

  TOUCH
    1 tap        = agla face (sleep mein ho to screen on)
    2 tap        = MENU (Music, Find Phone, Games, To-Do, Close)
    4 tap jaldi  = GAME start
    Menu mein    = tap = agla icon, lamba dabao (long press) = open
    Game mein    = tap = jump, 1.5 sec dabake rakho = game se bahar
    Power on     = "ANU" naam wali splash screen

  LIBRARIES
    U8g2 (by oliver)

  BOARD SETTINGS
    Board: ESP32C3 Dev Module
    USB CDC On Boot: Enabled

  COMMANDS
    FACE:0..8     0 Smile, 1 Heart eyes, 2 Wink, 3 Cool, 4 Laugh,
                  5 Sleepy, 6 Kiss, 7 Surprised, 8 Star eyes
    TEXT:hello    text (khali TEXT: = text hata do)
    STYLE:0..5    text style: 0 Normal, 1 Big, 2 Scroll, 3 Blink, 4 Box, 5 Wave
    THEME:0..5    0 Off, 1 Orbit circle, 2 Corner blink, 3 Running border,
                  4 Twinkle stars, 5 Corner spinners
    BRIGHT:0..100 screen brightness
    SLEEP:1/0     1 = screen off, 0 = screen on
    WAKE:SEC      screen kitni der eyes dikhaye (seconds) phir text, phir screen off
                  60 = 1 min, 180 = 3 min, 0 = hamesha on (eyes/text alternate)
    TXTIME:SEC    text kitni der dikhe (default 30). Screen off hone se pehle aata hai
                  Total on-time = WAKE + TXTIME (text khali ho to sirf WAKE)
    CALL:1/0      incoming call alert on/off
    SMS:1/0       sms alert on/off
    PBAT:1/0      phone battery alert on/off
    LOWBATT:NN    low battery level (percent)
    GAME          game start
    STATE         ESP ki saved settings app ko wapas bhejo
  MENU COMMANDS
    TODOCLR       to-do list saaf karo
    TODOADD:text  ek task jodo (max 6, har ek max 20 akshar)
    FOUND         phone mil gaya (Find Phone screen band)
  ESP -> APP (app ko ye handle karna hai)
    MUSIC:PLAYPAUSE / NEXT / PREV / VOLUP / VOLDOWN
    FINDPHONE:1 (phone bajao) / FINDPHONE:0 (band karo)
    TDONE:index:1/0   task done / undone
  EXTRA
    RING, MSG, PBATT:NN  (alerts)

  NOTE: Saari settings ESP ki flash mein save rehti hain. App band ho ya
  ESP restart ho, sab wahi rehta hai. App connect hote hi ESP khud
  "STATE:..." bhejta hai taaki app wahi settings dikha sake.
*/

#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <Preferences.h>
#include <math.h>
#include <Update.h>

// ---------- App se update (OTA, usi Bluetooth service se) ----------
bool otaRunning = false;
bool otaRestart = false;
size_t otaLeft = 0;
unsigned long otaLast = 0;       // aakhri data kab aaya
unsigned long otaDropUntil = 0;  // fail ke baad bacha hua data phenk do

// ---------- Pins ----------
#define PIN_SDA 0
#define PIN_SCL 1
#define PIN_TOUCH 4
#define HOLD_ENJOY_MS 10000   // itni der dabao = enjoy wali aankhein
#define HOLD_PAIR_MS  15000   // itni der dabao = pairing screen
#define PIN_BUZZER 3          // buzzer ka + / I/O pin
#define BUZZ_ON  HIGH         // 3-pin module ulta bajta ho to LOW
#define BUZZ_OFF LOW          // aur yahan HIGH

// ---------- Timing settings (yahan se badal sakte ho) ----------
#define FACE_MS    4000   // face kitni der dikhe
#define TEXT_MS    4500   // text kitni der dikhe
#define GAME_TAPS  4      // itne tap jaldi karne pe game start
#define TAP_WINDOW 600    // tapon ke beech max gap (ms)

// ---------- Bluetooth (Nordic UART) ----------
#define DEVICE_NAME  "ESP32-Buddy"
#define SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define RX_UUID      "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define TX_UUID      "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

// ---------- Display ----------
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE, PIN_SCL, PIN_SDA);

// ---------- State (ye sab flash mein save hota hai) ----------
Preferences prefs;
int  faceIndex   = 0;
int  brightness  = 70;
bool screenSleep = false;
bool alertCall   = true;
bool alertSms    = true;
bool alertPbat   = true;
bool alertApp    = true;           // NEW: app notification alert
int  lowBatt     = 20;
int  textStyle   = 0;
int  theme       = 0;
char customText[24] = "";
int  bestScore   = 0;
int  cBest       = 0;               // Hill Car ka best

bool dirty = false;                 // settings badli hain, flash mein likhni hain
unsigned long lastChange = 0;

unsigned long cycleStart = 0;       // screen on hone ka time (session start)
int  wakeSec = 60;                  // eyes kitni der (0 = hamesha on)
int  textSec = 30;                  // text kitni der, screen off se pehle
bool alertWas = false;

// ---------- Menu / To-do ----------
enum { MENU_NONE = 0, MENU_MAIN, MENU_MUSIC, MENU_FIND, MENU_TODO, MENU_GAMES };
int menuState = MENU_NONE;
int menuSel = 0;
unsigned long menuLast = 0;
unsigned long toastUntil = 0;

#define TODO_MAX 6
char todoItem[TODO_MAX][22];
int  todoCount = 0;
uint8_t todoDone = 0;               // bit i = i-th task done

void todoClear() { todoCount = 0; todoDone = 0; }

void todoAdd(const char *s) {
  if (!s[0] || todoCount >= TODO_MAX) return;
  strncpy(todoItem[todoCount], s, 21);
  todoItem[todoCount][21] = 0;
  todoCount++;
}

String todoRaw() {
  String r = "";
  for (int i = 0; i < todoCount; i++) {
    if (i) r += "|";
    r += todoItem[i];
  }
  return r;
}

void todoParse(const String &raw, int done) {
  todoClear();
  if (raw.length() == 0) return;
  int start = 0;
  while (true) {
    int p = raw.indexOf('|', start);
    String it = (p < 0) ? raw.substring(start) : raw.substring(start, p);
    todoAdd(it.c_str());
    if (p < 0) break;
    start = p + 1;
  }
  todoDone = done & ((1 << todoCount) - 1);
}
unsigned long alertUntil = 0;
char alertLine1[24] = "";
char alertLine2[48] = "";            // NEW: lamba message (pehle 24 tha)

bool deviceConnected = false;
int  connCount = 0;                  // NEW: kitne phone/app connected hain
unsigned long sendStateAt = 0;
BLECharacteristic *txChar = nullptr;

// ---------- Command queue ----------
#define QSIZE 8
String cmdQueue[QSIZE];
volatile int qHead = 0, qTail = 0;

void pushCmd(const String &s) {
  int next = (qHead + 1) % QSIZE;
  if (next == qTail) return;
  cmdQueue[qHead] = s;
  qHead = next;
}

void otaReply(const String &msg);

void otaFail(const String &why) {
  Update.abort();
  otaRunning = false;
  otaDropUntil = millis() + 3000;
  otaReply("OTA:ERROR:" + why);
}

// ---------- Pairing (code wala) ----------
bool authed = false;               // is phone ko ijazat hai?
int  pairCount = 0;                // kitne phone paired hain (0 = sab allowed)
String helloId = "";
String pairCode = "";
unsigned long pairUntil = 0;
int  pairTries = 0;
unsigned long enjoyUntil = 0;
int  lookX = 0, lookY = 0;         // pupil kidhar dekhe
bool allowed() { return authed || pairCount == 0; }

class ServerCB : public BLEServerCallbacks {
  void onConnect(BLEServer *s) {
    connCount++;
    deviceConnected = true;
    sendStateAt = millis() + 1500;   // app subscribe kar le phir state bhejo
    authed = false;                  // ek time par ek hi phone
    helloId = "";
  }
  void onDisconnect(BLEServer *s) {
    if (connCount > 0) connCount--;
    if (otaRunning && connCount == 0) { Update.abort(); otaRunning = false; }
    deviceConnected = connCount > 0;
    authed = false;
    BLEDevice::startAdvertising();
  }
};

class RxCB : public BLECharacteristicCallbacks {
  // Nayi BLE library (NimBLE) har message do baar deti hai:
  // isliye sirf ek wale raaste par kaam karo.
#if defined(CONFIG_NIMBLE_ENABLED)
  void onWrite(BLECharacteristic *c, ble_gap_conn_desc *desc) { receive(c); }
  void onWrite(BLECharacteristic *c) {}
#else
  void onWrite(BLECharacteristic *c) { receive(c); }
#endif

  void receive(BLECharacteristic *c) {
    if (otaRunning) {                       // update chal raha: ye file ka data hai
      size_t n = c->getLength();
      otaLast = millis();
      if (n > otaLeft) { otaFail("size mismatch"); return; }
      if (Update.write(c->getData(), n) != n) { otaFail(Update.errorString()); return; }
      otaLeft -= n;
      if (otaLeft == 0) {
        otaRunning = false;
        otaRestart = Update.end();
        otaReply(otaRestart ? String("OTA:DONE") : String("OTA:ERROR:") + Update.errorString());
      }
      return;
    }
    auto v = c->getValue();
    String s = String(v.c_str());
    if (millis() < otaDropUntil && !s.startsWith("OTABEGIN:")) {
      otaDropUntil = millis() + 3000;       // file ka bacha data: command mat samjho
      return;
    }
    if (s.startsWith("OTABEGIN:")) {
      if (!allowed()) { otaReply("OTA:ERROR:phone paired nahi hai"); return; }
      otaDropUntil = 0;
      otaLast = millis();
      otaLeft = s.substring(9).toInt();
      otaRunning = Update.begin(otaLeft);
      otaReply(otaRunning ? String("OTA:READY") : String("OTA:ERROR:") + Update.errorString());
      return;
    }
    s.replace("\r", "\n");
    int start = 0;
    while (start < (int)s.length()) {
      int nl = s.indexOf('\n', start);
      String line = (nl < 0) ? s.substring(start) : s.substring(start, nl);
      line.trim();
      if (line.length()) pushCmd(line);
      if (nl < 0) break;
      start = nl + 1;
    }
  }
};

void sendToApp(const String &msg) {
  if (!deviceConnected || !txChar) return;
  String m = msg + "\n";
  txChar->setValue((uint8_t *)m.c_str(), m.length());
  txChar->notify();
}

void otaReply(const String &msg) { sendToApp(msg); }

void sendState() {
  if (!allowed()) return;
  String s = "STATE:FACE=" + String(faceIndex);
  s += ";TEXT=" + String(customText);
  s += ";STYLE=" + String(textStyle);
  s += ";THEME=" + String(theme);
  s += ";BRIGHT=" + String(brightness);
  s += ";SLEEP=" + String(screenSleep ? 1 : 0);
  s += ";CALL=" + String(alertCall ? 1 : 0);
  s += ";SMS=" + String(alertSms ? 1 : 0);
  s += ";PBAT=" + String(alertPbat ? 1 : 0);
  s += ";LOWBATT=" + String(lowBatt);
  s += ";WAKE=" + String(wakeSec);
  s += ";TXTIME=" + String(textSec);
  sendToApp(s);
}

// ---------- Settings save/load ----------
void saveSettings() {
  prefs.putInt("face", faceIndex);
  prefs.putInt("bright", brightness);
  prefs.putInt("wake", wakeSec);
  prefs.putInt("txsec", textSec);
  prefs.putBool("call", alertCall);
  prefs.putBool("sms", alertSms);
  prefs.putBool("pbat", alertPbat);
  prefs.putBool("app", alertApp);
  prefs.putInt("low", lowBatt);
  prefs.putInt("style", textStyle);
  prefs.putInt("theme", theme);
  prefs.putString("text", customText);
  prefs.putString("todo", todoRaw());
  prefs.putInt("tdone", todoDone);
}

void markDirty() {
  dirty = true;
  lastChange = millis();
}

void loadSettings() {
  faceIndex   = prefs.getInt("face", 0);
  brightness  = prefs.getInt("bright", 70);
  screenSleep = false;                       // boot pe screen on
  wakeSec     = prefs.getInt("wake", 60);
  textSec     = prefs.getInt("txsec", 30);
  alertCall   = prefs.getBool("call", true);
  alertSms    = prefs.getBool("sms", true);
  alertPbat   = prefs.getBool("pbat", true);
  alertApp    = prefs.getBool("app", true);
  lowBatt     = prefs.getInt("low", 20);
  textStyle   = prefs.getInt("style", 0);
  theme       = prefs.getInt("theme", 0);
  bestScore   = prefs.getInt("best", 0);
  String t    = prefs.getString("text", "");
  t.toCharArray(customText, sizeof(customText));
  todoParse(prefs.getString("todo", ""), prefs.getInt("tdone", 0));
  pairCount = prefs.getInt("pcount", 0);
  cBest = prefs.getInt("cbest", 0);
}

void applyBrightness() {
  int c = map(constrain(brightness, 0, 100), 0, 100, 1, 255);
  u8g2.setContrast(c);
}

void applySleep() {
  u8g2.setPowerSave(screenSleep ? 1 : 0);
}

// ---------- Buzzer (bina rukawat ke beep) ----------
int buzzLeft = 0;                  // kitne on/off badlav bache
unsigned long buzzNext = 0;

void beep(int times) {
  buzzLeft = times * 2 - 1;
  digitalWrite(PIN_BUZZER, BUZZ_ON);
  buzzNext = millis() + 150;
}

void handleBuzzer() {
  if (buzzLeft <= 0 || millis() < buzzNext) return;
  buzzLeft--;
  digitalWrite(PIN_BUZZER, (buzzLeft % 2) ? BUZZ_ON : BUZZ_OFF);
  buzzNext = millis() + 150;
}

void showAlert(const char *l1, const char *l2, unsigned long ms = 5000) {
  strncpy(alertLine1, l1, sizeof(alertLine1) - 1);
  strncpy(alertLine2, l2, sizeof(alertLine2) - 1);
  alertLine1[sizeof(alertLine1) - 1] = 0;
  alertLine2[sizeof(alertLine2) - 1] = 0;
  alertUntil = millis() + ms;
  beep(ms >= 8000 ? 5 : 2);          // call = 5 beep, baaki = 2 beep
  if (screenSleep) {
    screenSleep = false;
    applySleep();
  }
}

// ---------- Game (Runner) ----------
#define GROUND 56
bool inGame = false;
int  gState = 0;                  // 0 = khel chal raha, 1 = game over
float gy = 0, gvy = 0;            // player ki height (ground se) aur speed
int  gScore = 0;
float gSpeed = 2.5;
int  nextGap = 80;
unsigned long gOverAt = 0;
struct Obs { float x; int w, h, oy; uint8_t type; bool on; } obs[3];
// type 0 = cactus, 1 = neeche udta bird (jump karo), 2 = upar udta bird (jump mat karo)

// ---------- Hill Car game ----------
bool carMode = false, cOver = false, cHeld = false, cAir = false;
float cDist, cSpd, cFuel, cY, cVy, cCan, cRock;
int  cStage, cTaps = 0;
unsigned long cBanner = 0, cOverAt = 0, cDown = 0, cLastTap = 0;
const char *cWeather[5] = {"DHOOP", "BARISH", "BARF", "RAAT", "KOHRA"};

float hillY(float x) {                       // zameen ki unchai
  float amp = min(9.0f, 3.0f + x / 600.0f);
  return 46 - amp * (sinf(x * 0.045f) + 0.6f * sinf(x * 0.11f + 1.7f));
}

void carStart() {
  inGame = true; carMode = true; cOver = false;
  cDist = 0; cSpd = 0; cFuel = 100; cStage = 1; cTaps = 0;
  cY = hillY(24); cVy = 0; cAir = false;
  cCan = 300; cRock = 900;
  cBanner = millis() + 1500;
}

void carEnd() {
  cOver = true; cOverAt = millis();
  if (cDist / 10 > cBest) { cBest = cDist / 10; prefs.putInt("cbest", cBest); }
}

void carUpdate() {
  float g0 = hillY(cDist + 24);
  float slope = hillY(cDist + 29) - hillY(cDist + 19);     // + = dhalaan neeche
  bool gas = cHeld && cFuel > 0;
  float vmax = min(6.0f, 3.5f + cStage * 0.3f);
  bool snow = (cStage - 1) % 5 == 2;
  if (!cAir) cSpd += (gas ? 0.08f : (snow ? -0.03f : -0.08f)) + slope * 0.008f;
  cSpd = constrain(cSpd, 0.0f, vmax);
  cDist += cSpd;
  cFuel = max(0.0f, cFuel - (gas ? 0.13f : 0.02f));

  float g = hillY(cDist + 24);
  cVy += 0.35f;
  if (cY + cVy >= g) { cVy = max(-4.0f, g - g0); cY = g; cAir = false; }
  else               { cY += cVy; cAir = (g - cY) > 1.5f; }

  if (cDist >= cCan) {                       // petrol
    cFuel = min(100.0f, cFuel + 40);
    cCan += 320 + random(0, 120);
  }
  if (cDist >= cRock) {                      // patthar: tez takraye to crash
    if (!cAir && cSpd > 2.8f) carEnd();
    cRock += 350 + random(0, 350);
  }
  int st = 1 + (int)(cDist / 900);
  if (st != cStage) { cStage = st; cBanner = millis() + 1500; cFuel = min(100.0f, cFuel + 15); }
  if (cFuel <= 0 && cSpd < 0.1f) carEnd();
}

void drawWeather(int w) {
  unsigned long t = millis();
  if (w == 0) {                              // dhoop
    u8g2.drawDisc(112, 17, 4);
    for (int k = 0; k < 8; k++) {
      float a = k * 0.785f + t / 900.0f;
      u8g2.drawPixel(112 + (int)(7 * cosf(a)), 17 + (int)(7 * sinf(a)));
    }
  } else if (w == 1 || w == 2) {             // barish / barf
    for (int i = 0; i < 14; i++) {
      int x = (i * 37 + 128 - (int)(t / (w == 1 ? 12 : 60)) % 128) % 128;
      int y = 10 + (i * 13 + t / (w == 1 ? 8 : 45)) % 40;
      if (w == 1) u8g2.drawLine(x, y, x - 1, y + 3);
      else        u8g2.drawPixel(x, y);
    }
  } else if (w == 3) {                       // raat
    u8g2.drawDisc(112, 17, 5);
    u8g2.setDrawColor(0); u8g2.drawDisc(115, 15, 5); u8g2.setDrawColor(1);
    for (int i = 0; i < 7; i++)
      if ((t / 300 + i) % 4) u8g2.drawPixel(i * 17 + 6, 12 + (i * 7) % 15);
  } else {                                   // kohra
    for (int y = 16; y < 40; y += 7)
      for (int x = (t / 80 + y) % 12; x < 128; x += 12) u8g2.drawHLine(x, y, 6);
  }
}

void drawCar() {
  if (!cOver) carUpdate();
  int w = (cStage - 1) % 5;
  drawWeather(w);
  for (int x = 0; x < 128; x++) {            // pahadiyan
    int y = (int)hillY(cDist + x);
    u8g2.drawPixel(x, y);
    u8g2.drawPixel(x, y + 1);
    if (x % 6 == 0) u8g2.drawVLine(x, y + 4, max(0, 63 - y - 4));
  }
  int cx = (int)(cCan - cDist) + 24;
  if (cx < 128) u8g2.drawFrame(cx - 3, (int)hillY(cCan) - 9, 6, 8);
  int rx = (int)(cRock - cDist) + 24;
  if (rx < 128) { int ry = (int)hillY(cRock); u8g2.drawTriangle(rx - 4, ry, rx, ry - 6, rx + 5, ry); }

  int y1 = (int)(cAir ? cY : hillY(cDist + 18)) - 3;   // pichla pahiya
  int y2 = (int)(cAir ? cY : hillY(cDist + 30)) - 3;   // agla pahiya
  int ym = (y1 + y2) / 2;
  u8g2.drawDisc(18, y1, 3);
  u8g2.drawDisc(30, y2, 3);
  for (int d = 4; d <= 6; d++) u8g2.drawLine(14, y1 - d, 34, y2 - d);
  u8g2.drawFrame(19, ym - 12, 10, 6);
  if (w == 3) { u8g2.drawLine(35, y2 - 5, 54, y2 - 9); u8g2.drawLine(35, y2 - 4, 54, y2 + 1); }

  u8g2.setFont(u8g2_font_5x7_tf);
  char buf[32];
  snprintf(buf, sizeof(buf), "S%d  %dm", cStage, (int)(cDist / 10));
  u8g2.drawStr(0, 7, buf);
  u8g2.drawStr(78, 7, "F");
  u8g2.drawFrame(85, 1, 43, 6);
  u8g2.drawBox(86, 2, (int)(cFuel * 0.41f), 4);
  if (!cOver && millis() < cBanner) {
    snprintf(buf, sizeof(buf), "STAGE %d - %s", cStage, cWeather[w]);
    u8g2.drawStr((128 - u8g2.getStrWidth(buf)) / 2, 22, buf);
  }
  if (cOver) {
    u8g2.setDrawColor(0); u8g2.drawBox(8, 12, 112, 40); u8g2.setDrawColor(1);
    u8g2.drawFrame(8, 12, 112, 40);
    const char *why = cFuel <= 0 ? "PETROL KHATAM" : "CRASH!";
    u8g2.drawStr((128 - u8g2.getStrWidth(why)) / 2, 23, why);
    snprintf(buf, sizeof(buf), "%dm  Best %dm", (int)(cDist / 10), cBest);
    u8g2.drawStr((128 - u8g2.getStrWidth(buf)) / 2, 34, buf);
    u8g2.drawStr(14, 46, "tap=again hold=exit");
  }
}

void gameStart() {
  carMode = false;
  inGame = true;
  gState = 0;
  gy = 0; gvy = 0;
  gScore = 0;
  gSpeed = 2.5;
  nextGap = 80;
  for (int i = 0; i < 3; i++) obs[i].on = false;
  if (screenSleep) { screenSleep = false; applySleep(); }
}

void gameExit() {
  inGame = false;
  cycleStart = millis();
}

void gameTap() {
  if (carMode) {                             // car: dabaye rakhna = race
    cDown = millis();
    if (cOver && millis() - cOverAt > 700) cTaps = 0;
    return;
  }
  if (gState == 0) {
    if (gy <= 0.1) gvy = 7.5;                      // jump
  } else if (millis() - gOverAt > 700) {
    gameStart();                                   // restart
  }
}

void gameUpdate() {
  // player physics
  gvy -= 0.9;
  gy += gvy;
  if (gy <= 0) { gy = 0; gvy = 0; }

  // obstacles move
  gSpeed = min(4.5f, 2.5f + gScore * 0.08f);
  float maxX = -999;
  for (int i = 0; i < 3; i++) {
    if (!obs[i].on) continue;
    obs[i].x -= gSpeed + (obs[i].type ? 0.8f : 0.0f);
    if (obs[i].x + obs[i].w < 0) { obs[i].on = false; gScore++; }
    else if (obs[i].x > maxX) maxX = obs[i].x;
  }
  // naya obstacle
  if (maxX < 128 - nextGap) {
    for (int i = 0; i < 3; i++) {
      if (!obs[i].on) {
        obs[i].on = true;
        obs[i].x = 128;
        int r = random(0, 100);
        if (gScore < 2 || r < 55) {          // cactus
          obs[i].type = 0;
          obs[i].w = random(6, 11);
          obs[i].h = random(8, 17);
          obs[i].oy = 0;
        } else if (r < 80) {                 // neeche wala bird: upar se kudo
          obs[i].type = 1;
          obs[i].w = 13; obs[i].h = 7; obs[i].oy = 3;
        } else {                             // upar wala bird: kudo mat, seedhe niklo
          obs[i].type = 2;
          obs[i].w = 13; obs[i].h = 7; obs[i].oy = 17;
        }
        nextGap = random(60, 110);
        break;
      }
    }
  }
  // collision (player: x 14..24, height 12)
  int pTop = GROUND - 12 - (int)gy;
  int pBot = GROUND - (int)gy;
  for (int i = 0; i < 3; i++) {
    if (!obs[i].on) continue;
    int ox = (int)obs[i].x;
    int oTop = GROUND - obs[i].oy - obs[i].h;
    int oBot = GROUND - obs[i].oy;
    if (ox < 23 && ox + obs[i].w > 15 && pBot > oTop + 1 && pTop < oBot) {
      gState = 1;
      gOverAt = millis();
      if (gScore > bestScore) {
        bestScore = gScore;
        prefs.putInt("best", bestScore);
      }
      return;
    }
  }
}

// Germs wala character: gola jism, kaante, aankhein aur muskaan
void drawGerm(int cx, int cy) {
  u8g2.drawDisc(cx, cy, 4);
  float wob = (millis() / 120) % 2 ? 0.2f : 0.0f;       // kaante halke se hilte hain
  for (int k = 0; k < 8; k++) {
    float a = k * 0.785f + wob;
    int x1 = cx + (int)(4 * cosf(a)), y1 = cy + (int)(4 * sinf(a));
    int x2 = cx + (int)(6.5f * cosf(a)), y2 = cy + (int)(6.5f * sinf(a));
    u8g2.drawLine(x1, y1, x2, y2);
    u8g2.drawDisc(x2, y2, 1);
  }
  u8g2.setDrawColor(0);
  u8g2.drawPixel(cx - 2, cy - 1);
  u8g2.drawPixel(cx + 1, cy - 1);
  u8g2.drawPixel(cx - 1, cy + 2);
  u8g2.drawPixel(cx, cy + 2);
  u8g2.setDrawColor(1);
}

void drawBird(int x, int top) {
  u8g2.drawBox(x + 2, top + 2, 8, 3);                    // body
  u8g2.drawBox(x + 9, top + 1, 3, 3);                    // sar
  u8g2.drawPixel(x + 12, top + 2);                       // chonch
  u8g2.drawPixel(x, top + 3);                            // poonch
  if ((millis() / 120) % 2) u8g2.drawLine(x + 4, top + 2, x + 2, top - 1);   // pankh upar
  else                      u8g2.drawLine(x + 4, top + 4, x + 2, top + 6);   // pankh neeche
}

void drawGame() {
  if (carMode) { drawCar(); return; }
  if (gState == 0) gameUpdate();

  u8g2.drawHLine(0, GROUND, 128);
  // player
  int py = GROUND - 12 - (int)gy;
  drawGerm(19, py + 5);
  // obstacles
  for (int i = 0; i < 3; i++) {
    if (!obs[i].on) continue;
    int x = (int)obs[i].x;
    int top = GROUND - obs[i].oy - obs[i].h;
    if (obs[i].type == 0) u8g2.drawBox(x, top, obs[i].w, obs[i].h);   // cactus
    else                  drawBird(x, top);                           // bird
  }

  u8g2.setFont(u8g2_font_6x10_tf);
  char buf[32];
  snprintf(buf, sizeof(buf), "%d", gScore);
  u8g2.drawStr(128 - u8g2.getStrWidth(buf) - 2, 10, buf);

  if (gState == 1) {
    u8g2.setFont(u8g2_font_helvB10_tr);
    int w = u8g2.getStrWidth("GAME OVER");
    u8g2.drawStr((128 - w) / 2, 24, "GAME OVER");
    u8g2.setFont(u8g2_font_6x10_tf);
    snprintf(buf, sizeof(buf), "Score %d  Best %d", gScore, bestScore);
    u8g2.drawStr((128 - u8g2.getStrWidth(buf)) / 2, 38, buf);
    u8g2.drawStr(10, 52, "tap=again hold=exit");
  }
}

// ---------- Menu (double tap se khulta hai) ----------
const char *mainLabel[5]  = {"Music", "Find Phone", "Games", "To-Do", "Close"};
const char *musicLabel[6] = {"Play / Pause", "Next song", "Previous song", "Volume +", "Volume -", "< Back"};

void menuOpen() {
  if (screenSleep) {
    screenSleep = false;
    applySleep();
    sendToApp("SLEEP:0");
  }
  menuState = MENU_MAIN;
  menuSel = 0;
  menuLast = millis();
}

void menuClose() {
  menuState = MENU_NONE;
  cycleStart = millis();
}

// chhota tap = agla option
void menuTap() {
  switch (menuState) {
    case MENU_MAIN:  menuSel = (menuSel + 1) % 5; break;
    case MENU_MUSIC: menuSel = (menuSel + 1) % 6; break;
    case MENU_TODO:  menuSel = (menuSel + 1) % (todoCount + 1); break;
    case MENU_GAMES: menuSel = (menuSel + 1) % 3; break;
    case MENU_FIND:
      sendToApp("FINDPHONE:0");
      menuState = MENU_MAIN;
      menuSel = 1;
      break;
  }
}

// long press = open / select
void menuLong() {
  switch (menuState) {
    case MENU_MAIN:
      if (menuSel == 0)      { menuState = MENU_MUSIC; menuSel = 0; }
      else if (menuSel == 1) { menuState = MENU_FIND; sendToApp("FINDPHONE:1"); }
      else if (menuSel == 2) { menuState = MENU_GAMES; menuSel = 0; }
      else if (menuSel == 3) { menuState = MENU_TODO; menuSel = 0; }
      else                   { menuClose(); }               // Close icon
      break;
    case MENU_MUSIC: {
      static const char *cmds[5] = {"MUSIC:PLAYPAUSE", "MUSIC:NEXT", "MUSIC:PREV", "MUSIC:VOLUP", "MUSIC:VOLDOWN"};
      if (menuSel < 5) {
        sendToApp(cmds[menuSel]);
        toastUntil = millis() + 700;
      } else {
        menuState = MENU_MAIN;
        menuSel = 0;
      }
      break;
    }
    case MENU_TODO:
      if (menuSel >= todoCount) {          // Back
        menuState = MENU_MAIN;
        menuSel = 3;
      } else {                             // task done / undone
        todoDone ^= (1 << menuSel);
        sendToApp("TDONE:" + String(menuSel) + ":" + String((todoDone >> menuSel) & 1));
        markDirty();
        toastUntil = millis() + 700;
      }
      break;
    case MENU_FIND:
      menuTap();
      break;
    case MENU_GAMES:
      if (menuSel == 0)      { menuState = MENU_NONE; gameStart(); }
      else if (menuSel == 1) { menuState = MENU_NONE; carStart(); }
      else                   { menuState = MENU_MAIN; menuSel = 2; }
      break;
  }
}

void drawIcon(int i) {                     // bada 40x40 icon, screen ke beech
  const int x = 44, y = 1;
  switch (i) {
    case 0:   // music note
      u8g2.drawDisc(x + 11, y + 32, 6);
      u8g2.drawDisc(x + 29, y + 28, 6);
      u8g2.drawBox(x + 15, y + 8, 3, 25);
      u8g2.drawBox(x + 33, y + 4, 3, 25);
      for (int k = 0; k < 6; k++) u8g2.drawLine(x + 15, y + 8 + k, x + 35, y + 4 + k);
      break;
    case 1:   // phone + waves
      u8g2.drawRFrame(x + 11, y + 1, 18, 38, 4);
      u8g2.drawRFrame(x + 12, y + 2, 16, 36, 3);
      u8g2.drawHLine(x + 16, y + 6, 8);
      u8g2.drawDisc(x + 20, y + 33, 2);
      u8g2.drawVLine(x + 6, y + 13, 14);
      u8g2.drawVLine(x + 1, y + 8, 24);
      u8g2.drawVLine(x + 33, y + 13, 14);
      u8g2.drawVLine(x + 38, y + 8, 24);
      break;
    case 2:   // gamepad
      u8g2.drawRBox(x - 2, y + 9, 44, 25, 10);
      u8g2.setDrawColor(0);
      u8g2.drawBox(x + 5, y + 20, 13, 4);
      u8g2.drawBox(x + 9, y + 16, 4, 12);
      u8g2.drawDisc(x + 28, y + 19, 3);
      u8g2.drawDisc(x + 34, y + 25, 3);
      u8g2.setDrawColor(1);
      break;
    case 3:   // checklist
      u8g2.drawRFrame(x + 4, y + 1, 32, 39, 3);
      for (int k = 0; k < 3; k++) {
        int ly = y + 9 + k * 11;
        u8g2.drawLine(x + 9, ly, x + 11, ly + 3);
        u8g2.drawLine(x + 11, ly + 3, x + 15, ly - 2);
        u8g2.drawBox(x + 19, ly, 12, 2);
      }
      break;
    case 4:   // close (X)
      u8g2.drawCircle(x + 20, y + 20, 19);
      for (int k = -1; k <= 1; k++) {
        u8g2.drawLine(x + 12 + k, y + 12, x + 28 + k, y + 28);
        u8g2.drawLine(x + 28 + k, y + 12, x + 12 + k, y + 28);
      }
      break;
  }
}

const char *musicItem(int i) { return musicLabel[i]; }
const char *gameItem(int i) { return i == 0 ? "Germ Run" : i == 1 ? "Hill Car" : "< Back"; }

const char *todoShow(int i) {
  static char b[26];
  if (i >= todoCount) return "< Back";
  snprintf(b, sizeof(b), "[%c] %.16s", ((todoDone >> i) & 1) ? 'x' : ' ', todoItem[i]);
  return b;
}

void drawList(const char *title, int n, const char *(*get)(int), int sel) {
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 9, title);
  int first = (sel >= 4) ? sel - 3 : 0;
  for (int r = 0; r < 4 && first + r < n; r++) {
    int i = first + r;
    int y = 12 + r * 13;
    if (i == sel) {
      u8g2.drawRBox(0, y, 128, 12, 2);
      u8g2.setDrawColor(0);
    }
    u8g2.drawStr(4, y + 10, get(i));
    u8g2.setDrawColor(1);
  }
}

void drawMenu() {
  switch (menuState) {
    case MENU_MAIN: {                        // ek screen = ek bada icon
      drawIcon(menuSel);
      u8g2.setFont(u8g2_font_helvB10_tr);
      int w = u8g2.getStrWidth(mainLabel[menuSel]);
      u8g2.drawStr((128 - w) / 2, 54, mainLabel[menuSel]);
      for (int i = 0; i < 5; i++) {          // neeche dots: kaunsi screen hai
        if (i == menuSel) u8g2.drawBox(48 + i * 8, 59, 5, 5);
        else              u8g2.drawBox(50 + i * 8, 61, 2, 2);
      }
      break;
    }
    case MENU_GAMES:
      drawList("GAMES", 3, gameItem, menuSel);
      break;
    case MENU_MUSIC:
      drawList("MUSIC", 6, musicItem, menuSel);
      break;
    case MENU_TODO:
      drawList(todoCount ? "TO-DO (hold = done)" : "TO-DO (empty)", todoCount + 1, todoShow, menuSel);
      break;
    case MENU_FIND: {
      for (int k = 0; k < 3; k++) {
        int r = ((millis() / 60) + k * 8) % 24;
        u8g2.drawCircle(64, 36, r);
      }
      u8g2.drawRFrame(59, 28, 10, 16, 2);
      u8g2.setFont(u8g2_font_6x10_tf);
      u8g2.drawStr(25, 9, "FINDING PHONE...");
      u8g2.drawStr(30, 63, "tap = stop");
      break;
    }
  }
  if (millis() < toastUntil) {
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(110, 9, "OK");
  }
}

// ---------- Pairing ----------
bool isPaired(const String &id) {
  for (int i = 0; i < pairCount; i++)
    if (prefs.getString(("p" + String(i)).c_str(), "") == id) return true;
  return false;
}

void addPhone(const String &id) {
  if (isPaired(id)) return;
  if (pairCount >= 5) {            // sabse purana hata do
    for (int i = 0; i < 4; i++)
      prefs.putString(("p" + String(i)).c_str(), prefs.getString(("p" + String(i + 1)).c_str(), ""));
    pairCount = 4;
  }
  prefs.putString(("p" + String(pairCount)).c_str(), id);
  prefs.putInt("pcount", ++pairCount);
}

void startPairing() {
  pairCode = String(esp_random() % 900000 + 100000);   // har baar naya code
  pairTries = 0;
  pairUntil = millis() + 60000;
  enjoyUntil = 0;
  if (screenSleep) { screenSleep = false; applySleep(); }
}

void drawPairing() {
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(4, 10, "PAIR: ESP32-Buddy");
  u8g2.drawStr(10, 62, "Anu app mein daalo");
  u8g2.setFont(u8g2_font_logisoso28_tn);
  u8g2.drawStr((128 - u8g2.getStrWidth(pairCode.c_str())) / 2, 47, pairCode.c_str());
}

// ---------- Command parser ----------
void handleCommand(const String &line) {
  String cmd = line, val = "";
  int p = line.indexOf(':');
  if (p >= 0) {
    cmd = line.substring(0, p);
    val = line.substring(p + 1);
  }
  cmd.trim();
  cmd.toUpperCase();
  bool persist = true;      // kya ye command flash mein save honi chahiye

  if (cmd == "HELLO") {
    helloId = val;
    authed = isPaired(val);
    sendToApp(allowed() ? "AUTH:OK" : "AUTH:NO");
    return;
  }
  if (cmd == "PAIR") {
    if (millis() < pairUntil && val == pairCode && helloId.length()) {
      addPhone(helloId);
      authed = true;
      pairUntil = 0;
      sendToApp("AUTH:OK");
      showAlert("PAIRED", "Phone added", 3000);
    } else {
      if (++pairTries >= 5) pairUntil = 0;     // 5 galat code = band
      sendToApp("AUTH:NO");
    }
    return;
  }
  if (!allowed()) { sendToApp("AUTH:NO"); return; }

  if (cmd == "FACE") {
    faceIndex = constrain(val.toInt(), 0, 11);
    cycleStart = millis();            // pehle face dikhe
  } else if (cmd == "TEXT") {
    val.trim();
    val.substring(0, 21).toCharArray(customText, sizeof(customText));
    cycleStart = millis();            // pehle face, phir text
  } else if (cmd == "STYLE") {
    textStyle = constrain(val.toInt(), 0, 5);
  } else if (cmd == "THEME") {
    theme = constrain(val.toInt(), 0, 5);
  } else if (cmd == "BRIGHT") {
    brightness = constrain(val.toInt(), 0, 100);
    applyBrightness();
  } else if (cmd == "SLEEP") {
    screenSleep = (val.toInt() == 1);
    applySleep();
    if (!screenSleep) cycleStart = millis();   // naya wake session
  } else if (cmd == "CALL") {
    alertCall = (val.toInt() == 1);
  } else if (cmd == "SMS") {
    alertSms = (val.toInt() == 1);
  } else if (cmd == "PBAT") {
    alertPbat = (val.toInt() == 1);
  } else if (cmd == "APP") {                    // NEW
    alertApp = (val.toInt() == 1);
  } else if (cmd == "LOWBATT") {
    lowBatt = constrain(val.toInt(), 5, 90);
  } else if (cmd == "TODOCLR") {
    todoClear();
  } else if (cmd == "TODOADD") {
    val.trim();
    todoAdd(val.c_str());
  } else if (cmd == "FOUND") {
    if (menuState == MENU_FIND) {
      menuState = MENU_MAIN;
      menuSel = 1;
      menuLast = millis();
    }
    persist = false;
  } else if (cmd == "WAKE") {
    wakeSec = constrain(val.toInt(), 0, 36000);
    cycleStart = millis();
  } else if (cmd == "TXTIME") {
    textSec = constrain(val.toInt(), 5, 600);
    cycleStart = millis();
  } else if (cmd == "GAME") {
    gameStart();
    persist = false;
  } else if (cmd == "STATE") {
    sendState();
    return;
  } else if (cmd == "RING") {
    if (alertCall) showAlert("INCOMING", "CALL", 8000);
    persist = false;
  } else if (cmd == "MSG") {
    if (alertSms) showAlert("NEW", "SMS", 5000);
    persist = false;
  } else if (cmd == "NOTIF") {                  // NEW: NOTIF:WhatsApp|Rahul: hi
    if (alertApp) {
      int bar = val.indexOf('|');
      String a = (bar < 0) ? String("NOTIF") : val.substring(0, bar);
      String m = (bar < 0) ? val : val.substring(bar + 1);
      showAlert(a.c_str(), m.c_str(), 6000);
    }
    persist = false;
  } else if (cmd == "PBATT") {
    int b = val.toInt();
    if (alertPbat && b <= lowBatt) {
      char buf[24];
      snprintf(buf, sizeof(buf), "PHONE %d%%", b);
      showAlert("LOW BATTERY", buf, 6000);
    }
    persist = false;
  } else {
    sendToApp("ERR:" + line);
    return;
  }
  if (persist) markDirty();
  sendToApp("OK:" + line);
}

// ---------- Face drawing ----------
const int EX_L = 38, EX_R = 90, EY = 26;

void eyeOpen(int x, int y, bool blink) {
  if (blink) u8g2.drawRBox(x - 11, y - 1, 22, 4, 2);
  else {
    u8g2.drawRBox(x - 11, y - 14, 22, 28, 7);
    u8g2.setDrawColor(0);
    u8g2.drawDisc(x + lookX, y + lookY, 5);      // pupil
    u8g2.setDrawColor(1);
    u8g2.drawDisc(x + lookX + 2, y + lookY - 2, 1);
  }
}

void pandaEye(int x) {
  u8g2.drawFilledEllipse(x, 28, 16, 13);
  u8g2.setDrawColor(0);
  u8g2.drawDisc(x + lookX, 28 + lookY / 2, 6);
  u8g2.setDrawColor(1);
  u8g2.drawDisc(x + lookX + 2, 26 + lookY / 2, 2);
}

void drawPanda() {
  u8g2.drawDisc(12, 11, 10);
  u8g2.drawDisc(115, 11, 10);
  pandaEye(38);
  pandaEye(90);
  u8g2.drawFilledEllipse(64, 47, 6, 4);
  u8g2.drawLine(64, 51, 57, 57);
  u8g2.drawLine(64, 51, 71, 57);
}

void drawRobot() {
  u8g2.drawVLine(64, 3, 9);
  u8g2.drawDisc(64, 3, (millis() / 400) % 2 ? 3 : 2);
  for (int x = 38; x <= 90; x += 52) {
    u8g2.drawFrame(x - 15, 14, 30, 24);
    u8g2.drawBox(x - 5 + lookX, 21 + lookY / 2, 10, 10);
  }
  u8g2.drawFrame(40, 46, 48, 12);
  for (int x = 48; x < 88; x += 8) u8g2.drawVLine(x, 46, 12);
}

void kittyEye(int x, bool blink) {
  if (blink) { u8g2.drawBox(x - 12, 29, 24, 3); return; }
  u8g2.drawFilledEllipse(x, 30, 13, 11);
  u8g2.setDrawColor(0);
  u8g2.drawRBox(x - 3 + lookX, 22 + lookY / 2, 6, 17, 2);
  u8g2.setDrawColor(1);
}

void drawKitty(bool blink) {
  u8g2.drawTriangle(10, 22, 18, 0, 40, 12);
  u8g2.drawTriangle(118, 22, 110, 0, 88, 12);
  kittyEye(40, blink);
  kittyEye(88, blink);
  u8g2.drawTriangle(60, 44, 69, 44, 64, 49);
  u8g2.drawLine(64, 49, 58, 54);
  u8g2.drawLine(64, 49, 70, 54);
  for (int d = 0; d < 2; d++) {
    u8g2.drawLine(4, 44 + d * 9, 30, 48 + d * 4);
    u8g2.drawLine(123, 44 + d * 9, 97, 48 + d * 4);
  }
}

void heart(int cx, int cy, int r);

void drawEnjoy() {                 // aankhein upar, maze mein
  lookX = 0; lookY = -8;
  eyeOpen(EX_L, EY, false);
  eyeOpen(EX_R, EY, false);
  u8g2.drawEllipse(64, 46, 14, 10, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
  u8g2.drawEllipse(64, 46, 13, 9, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
  int up = (millis() / 250) % 4;
  heart(10, 22 - up * 3, 3);
  heart(118, 18 - up * 3, 3);
}
void happyArc(int x, int y) {
  for (int r = 0; r < 3; r++)
    u8g2.drawEllipse(x, y + 5, 12 - r, 9 - r, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
}
void sleepArc(int x, int y) {
  for (int r = 0; r < 3; r++)
    u8g2.drawEllipse(x, y - 4, 12 - r, 8 - r, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
}
void heart(int cx, int cy, int r) {
  u8g2.drawDisc(cx - r, cy, r);
  u8g2.drawDisc(cx + r, cy, r);
  u8g2.drawTriangle(cx - 2 * r, cy + 1, cx + 2 * r, cy + 1, cx, cy + 2 * r + 2);
}
void star(int cx, int cy, int r) {
  int d = (r * 2) / 3;
  u8g2.drawLine(cx - r, cy, cx + r, cy);
  u8g2.drawLine(cx - r, cy + 1, cx + r, cy + 1);
  u8g2.drawLine(cx, cy - r, cx, cy + r);
  u8g2.drawLine(cx + 1, cy - r, cx + 1, cy + r);
  u8g2.drawLine(cx - d, cy - d, cx + d, cy + d);
  u8g2.drawLine(cx - d, cy + d, cx + d, cy - d);
}

void drawFace(int f) {
  unsigned long t = millis();
  bool blink = (t % 3200) < 140;
  bool beat  = (t / 350) % 2;
  int  bob   = ((t / 500) % 2);
  static const int8_t lx[4] = {0, -4, 0, 4};
  lookX = lx[(t / 1300) % 4];
  lookY = 0;

  switch (f) {
    case 9:  drawPanda(); break;
    case 10: drawRobot(); break;
    case 11: drawKitty(blink); break;
    case 0:
      eyeOpen(EX_L, EY, blink);
      eyeOpen(EX_R, EY, blink);
      break;
    case 1:
      heart(EX_L, EY - 6, beat ? 8 : 7);
      heart(EX_R, EY - 6, beat ? 8 : 7);
      break;
    case 2:
      eyeOpen(EX_L, EY, false);
      happyArc(EX_R, EY);
      break;
    case 3:
      u8g2.drawRBox(EX_L - 16, EY - 9, 32, 20, 4);
      u8g2.drawRBox(EX_R - 16, EY - 9, 32, 20, 4);
      u8g2.drawBox(EX_L + 16, EY - 6, EX_R - EX_L - 32, 4);
      u8g2.setDrawColor(0);
      u8g2.drawLine(EX_L - 11, EY - 5, EX_L - 5, EY - 5);
      u8g2.drawLine(EX_R - 11, EY - 5, EX_R - 5, EY - 5);
      u8g2.setDrawColor(1);
      break;
    case 4: {
      int j = beat ? -2 : 0;
      happyArc(EX_L, EY + j);
      happyArc(EX_R, EY + j);
      break;
    }
    case 5:
      sleepArc(EX_L, EY);
      sleepArc(EX_R, EY);
      u8g2.setFont(u8g2_font_6x10_tf);
      u8g2.drawStr(104, 14 - bob * 3, "z");
      u8g2.drawStr(112, 8 - bob * 3, "Z");
      break;
    case 6:
      eyeOpen(EX_L, EY, false);
      happyArc(EX_R, EY);
      heart(64, 46 - (beat ? 2 : 0), 3);
      break;
    case 7:
      u8g2.drawCircle(EX_L, EY, 13);
      u8g2.drawCircle(EX_R, EY, 13);
      u8g2.drawDisc(EX_L, EY, beat ? 5 : 4);
      u8g2.drawDisc(EX_R, EY, beat ? 5 : 4);
      break;
    case 8:
      star(EX_L, EY, beat ? 13 : 9);
      star(EX_R, EY, beat ? 9 : 13);
      break;
  }
}

// ---------- Themes (background animation) ----------
void perimPoint(int p, int &x, int &y) {
  const int W = 126, H = 62;
  p %= 2 * (W + H);
  if (p < W)              { x = 1 + p;              y = 1; }
  else if (p < W + H)     { x = 126;                y = 1 + (p - W); }
  else if (p < 2 * W + H) { x = 126 - (p - W - H);  y = 62; }
  else                    { x = 1;                  y = 62 - (p - 2 * W - H); }
}

void drawTheme(int th, unsigned long t) {
  switch (th) {
    case 1: {   // Orbit: chhote circle ghoomte hue
      for (int i = 0; i < 6; i++) {
        float a = t / 600.0f + i * 1.047f;
        int x = 64 + (int)(60 * cosf(a));
        int y = 32 + (int)(29 * sinf(a));
        u8g2.drawDisc(x, y, i == 0 ? 3 : 2);
      }
      break;
    }
    case 2: {   // Corner blink
      if ((t / 400) % 2) {
        u8g2.drawHLine(0, 0, 9);     u8g2.drawVLine(0, 0, 9);
        u8g2.drawHLine(119, 0, 9);   u8g2.drawVLine(127, 0, 9);
        u8g2.drawHLine(0, 63, 9);    u8g2.drawVLine(0, 55, 9);
        u8g2.drawHLine(119, 63, 9);  u8g2.drawVLine(127, 55, 9);
      }
      break;
    }
    case 3: {   // Border par daudta dot (peeche tail)
      int base = (t / 6) % 376;
      for (int k = 0; k < 4; k++) {
        int x, y;
        perimPoint(base - k * 5 + 376, x, y);
        u8g2.drawDisc(x, y, k == 0 ? 2 : 1);
      }
      break;
    }
    case 4: {   // Twinkle stars
      static const uint8_t sx[10] = {6, 120, 10, 118, 30, 98, 4, 123, 60, 70};
      static const uint8_t sy[10] = {6, 8, 55, 54, 4, 3, 30, 32, 2, 60};
      for (int i = 0; i < 10; i++) {
        if (((t / 200) + i * 3) % 5 < 2) {
          u8g2.drawPixel(sx[i], sy[i]);
          u8g2.drawPixel(sx[i] - 1, sy[i]);
          u8g2.drawPixel(sx[i] + 1, sy[i]);
          u8g2.drawPixel(sx[i], sy[i] - 1);
          u8g2.drawPixel(sx[i], sy[i] + 1);
        }
      }
      break;
    }
    case 5: {   // Corner mein ghoomte circle
      static const uint8_t cx[4] = {9, 118, 9, 118};
      static const uint8_t cy[4] = {9, 9, 54, 54};
      float a = t / 150.0f;
      for (int i = 0; i < 4; i++) {
        float dir = (i % 2) ? -1.0f : 1.0f;
        u8g2.drawCircle(cx[i], cy[i], 7);
        u8g2.drawLine(cx[i], cy[i],
                      cx[i] + (int)(7 * cosf(a * dir)),
                      cy[i] + (int)(7 * sinf(a * dir)));
      }
      break;
    }
  }
}

// ---------- Text styles ----------
void drawTextStyled(unsigned long t) {
  int st = textStyle;
  const uint8_t *font = u8g2_font_helvB10_tr;
  if (st == 1) font = u8g2_font_ncenB14_tr;
  if (st == 5) font = u8g2_font_6x13B_tf;
  u8g2.setFont(font);

  int w = u8g2.getStrWidth(customText);
  int base = (st == 1) ? 40 : 37;

  if (st == 5) {            // Wave: har akshar upar neeche
    int x = (128 - w) / 2;
    for (int i = 0; customText[i]; i++) {
      int y = base + (int)(5 * sinf(t / 150.0f + i * 0.6f));
      u8g2.drawGlyph(x, y, customText[i]);
      x += 6;
    }
    return;
  }

  bool scroll = (st == 2) || (w > 124) || (st == 4 && w > 112);
  if (scroll) {             // Scroll
    int span = w + 128;
    int x = 128 - (int)((t / 12) % span);
    u8g2.drawStr(x, base, customText);
    return;
  }

  int x = (128 - w) / 2;
  if (st == 3) {            // Blink
    if ((t / 350) % 2) return;
  }
  if (st == 4) {            // Box (ulta rang)
    u8g2.drawRBox(x - 6, base - 14, w + 12, 20, 4);
    u8g2.setDrawColor(0);
    u8g2.drawStr(x, base, customText);
    u8g2.setDrawColor(1);
    return;
  }
  u8g2.drawStr(x, base, customText);
}

void drawScreen() {
  u8g2.clearBuffer();
  unsigned long now = millis();

  if (inGame) {
    drawGame();
  } else if (now < pairUntil) {
    drawPairing();
  } else if (now < enjoyUntil) {
    drawEnjoy();
  } else if (now < alertUntil) {
    alertWas = true;
    // NEW: lamba naam/message ho to chhota font aur scroll
    u8g2.setFont(u8g2_font_ncenB14_tr);
    int w1 = u8g2.getStrWidth(alertLine1);
    if (w1 > 120) {
      u8g2.setFont(u8g2_font_helvB10_tr);
      w1 = u8g2.getStrWidth(alertLine1);
    }
    u8g2.drawStr((128 - w1) / 2, 26, alertLine1);

    u8g2.setFont(u8g2_font_helvB10_tr);
    int w2 = u8g2.getStrWidth(alertLine2);
    if (w2 > 120) {
      int x = 128 - (int)((now / 12) % (w2 + 128));
      u8g2.drawStr(x, 50, alertLine2);
    } else {
      u8g2.drawStr((128 - w2) / 2, 50, alertLine2);
    }
    u8g2.drawFrame(0, 0, 128, 64);
  } else if (menuState) {
    drawMenu();
  } else {
    if (alertWas) { alertWas = false; cycleStart = now; }   // alert ke baad timer dobara
    drawTheme(theme, now);
    unsigned long el = now - cycleStart;
    if (wakeSec == 0) {                       // hamesha on: eyes/text alternate
      unsigned long ph = el % (FACE_MS + TEXT_MS);
      if (!customText[0] || ph < FACE_MS) drawFace(faceIndex);
      else drawTextStyled(ph - FACE_MS);
    } else if (el < wakeSec * 1000UL || !customText[0]) {
      drawFace(faceIndex);                    // pehle WAKE seconds eyes
    } else {
      drawTextStyled(el - wakeSec * 1000UL);  // phir TXTIME seconds text
    }
  }
  u8g2.sendBuffer();
}

// ---------- Power on splash: "Anu" naam ----------
void bootSplash() {
  const char *name = "Anu";
  static const uint8_t spx[5] = {10, 116, 18, 110, 64};
  static const uint8_t spy[5] = {14, 12, 52, 54, 5};
  u8g2.setFont(u8g2_font_logisoso28_tr);
  int w = u8g2.getStrWidth(name);
  int x0 = (128 - w) / 2;
  unsigned long st = millis();

  while (millis() - st < 2600) {
    unsigned long t = millis() - st;
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_logisoso28_tr);

    int n = (int)(t / 450) + 1;                 // akshar ek-ek karke aate hain
    if (n > 3) n = 3;
    char tmp[4];
    for (int i = 0; i < 3; i++) tmp[i] = name[i];
    tmp[n] = 0;
    u8g2.drawStr(x0, 40, tmp);

    int ul = (int)(t * w / 1400);               // neeche line badhti hai
    if (ul > w) ul = w;
    u8g2.drawHLine(x0, 46, ul);
    u8g2.drawHLine(x0, 47, ul);

    for (int i = 0; i < 5; i++) {               // chamakte sitare
      if (((t / 150) + i) % 3 == 0) {
        u8g2.drawPixel(spx[i], spy[i]);
        u8g2.drawPixel(spx[i] - 1, spy[i]);
        u8g2.drawPixel(spx[i] + 1, spy[i]);
        u8g2.drawPixel(spx[i], spy[i] - 1);
        u8g2.drawPixel(spx[i], spy[i] + 1);
      }
    }
    if (t > 1400) heart(64, 53, ((t / 250) % 2) ? 3 : 2);   // dil dhadakta hua

    u8g2.sendBuffer();
    delay(30);
  }
}

// ---------- Setup ----------
void setup() {
  Serial.begin(115200);

  pinMode(PIN_TOUCH, INPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, BUZZ_OFF);
  Wire.begin(PIN_SDA, PIN_SCL);
  u8g2.begin();
  prefs.begin("anubuddy", false);
  loadSettings();
  applyBrightness();
  applySleep();
  randomSeed(micros());
  bootSplash();                       // power on pe "Anu" naam
  cycleStart = millis();

  BLEDevice::init(DEVICE_NAME);
  BLEDevice::setMTU(517);
  BLEServer *server = BLEDevice::createServer();
  server->setCallbacks(new ServerCB());

  BLEService *service = server->createService(SERVICE_UUID);

  txChar = service->createCharacteristic(TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  txChar->addDescriptor(new BLE2902());

  BLECharacteristic *rxChar = service->createCharacteristic(
      RX_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rxChar->setCallbacks(new RxCB());

  service->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(SERVICE_UUID);
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();

  Serial.println("Anu Buddy ready. Bluetooth name: " DEVICE_NAME);
}

// ---------- Touch ----------
unsigned long lastDraw = 0;
bool lastTouch = false;
unsigned long pressStart = 0;
unsigned long lastPressTime = 0;
bool holdHandled = false;
int tapCount = 0;
unsigned long lastTapTime = 0;
bool longArmed = false;
int  longStage = 0;

void handleTouch() {
  bool now = digitalRead(PIN_TOUCH) == HIGH;

  if (now && !lastTouch && millis() - lastPressTime > 120) {   // naya tap
    lastPressTime = millis();
    pressStart = millis();
    holdHandled = false;
    longArmed = !inGame && !menuState;
    longStage = 0;

    if (inGame) {
      gameTap();                    // game mein turant jump
    } else if (menuState) {
      menuLast = millis();          // menu mein tap/long press neeche handle hota hai
    } else if (screenSleep) {       // sleep mein tap = turant wake
      screenSleep = false;
      applySleep();
      cycleStart = millis();
      sendToApp("SLEEP:0");
    } else {
      tapCount++;
      lastTapTime = millis();
      if (tapCount >= GAME_TAPS) {  // jaldi jaldi 4 tap = game
        tapCount = 0;
        gameStart();
      }
    }
  }

  // game mein lamba dabao = bahar
  cHeld = now;
  if (carMode && inGame) {
    if (!now && lastTouch && !cOver && millis() - pressStart < 220) {   // 3 jaldi tap = bahar
      cTaps = (millis() - cLastTap < 450) ? cTaps + 1 : 1;
      cLastTap = millis();
      if (cTaps >= 3) gameExit();
    }
    if (cOver && now && !holdHandled && cDown > cOverAt && millis() - cDown > 1200) {
      holdHandled = true;
      gameExit();
    }
    if (cOver && !now && lastTouch && cDown > cOverAt + 700 && millis() - cDown < 600) carStart();
  }
  if (inGame && !carMode && now && !holdHandled && millis() - pressStart > 1500) {
    holdHandled = true;
    gameExit();
  }

  // menu: lamba dabao = open/select, chhota tap (chhodte hi) = agla icon
  if (menuState && now && !holdHandled && millis() - pressStart > 700) {
    holdHandled = true;
    menuLast = millis();
    menuLong();
  }
  if (menuState && !now && lastTouch && !holdHandled) {
    menuLast = millis();
    menuTap();
  }
  // normal screen par lamba dabao: 10 sec = enjoy, 15 sec = pairing
  if (now && longArmed && !inGame && !menuState) {
    unsigned long held = millis() - pressStart;
    if (held > 1500) { tapCount = 0; cycleStart = millis(); }
    if (longStage < 2 && held >= HOLD_PAIR_MS) { longStage = 2; startPairing(); }
    else if (longStage < 2 && held >= HOLD_ENJOY_MS) { longStage = 1; enjoyUntil = millis() + 3000; }
  }
  lastTouch = now;

  // tap window khatam: 1 tap = wake / agla face
  if (!inGame && !now && tapCount > 0 && millis() - lastTapTime > TAP_WINDOW) {
    if (tapCount == 2) {              // double tap = menu
      menuOpen();
    } else if (tapCount == 1) {
      if (screenSleep) {
        screenSleep = false;
        applySleep();
        markDirty();
      } else {
        faceIndex = (faceIndex + 1) % 12;
        cycleStart = millis();
        markDirty();
        sendToApp("FACE:" + String(faceIndex));
      }
    }
    tapCount = 0;
  }
}

void loop() {
  handleBuzzer();
  handleTouch();
  if (otaRestart) { delay(1000); ESP.restart(); }
  if (otaRunning && millis() - otaLast > 15000) otaFail("data ruk gaya");
  if (otaRunning) { delay(5); return; }   // update ke time baaki kaam band

  while (qTail != qHead) {
    String c = cmdQueue[qTail];
    qTail = (qTail + 1) % QSIZE;
    Serial.println("CMD: " + c);
    handleCommand(c);
  }

  // connect hone ke baad saved state app ko bhejo
  if (sendStateAt && millis() > sendStateAt) {
    sendStateAt = 0;
    sendState();
  }

  // settings flash mein save (thodi der baad, baar baar likhne se bachne ke liye)
  if (dirty && millis() - lastChange > 1500) {
    dirty = false;
    saveSettings();
  }

  // auto screen off: WAKE sec eyes + TXTIME sec text (text ho to) ke baad
  // menu 20 sec koi kaam na ho to band (Find Phone 2 min)
  if (menuState) {
    unsigned long lim = (menuState == MENU_FIND) ? 120000UL : 20000UL;
    if (millis() - menuLast > lim) {
      if (menuState == MENU_FIND) sendToApp("FINDPHONE:0");
      menuClose();
    }
  }

  if (millis() < pairUntil) cycleStart = millis();

  if (!screenSleep && !inGame && !menuState && wakeSec > 0 && !alertWas && millis() >= alertUntil) {
    unsigned long total = wakeSec * 1000UL + (customText[0] ? textSec * 1000UL : 0);
    if (millis() - cycleStart > total) {
      screenSleep = true;
      applySleep();
      sendToApp("SLEEP:1");
    }
  }

  if (!screenSleep || inGame) {
    unsigned long gap = inGame ? 30 : 50;
    if (millis() - lastDraw > gap) {
      lastDraw = millis();
      drawScreen();
    }
  }
  delay(5);
}
