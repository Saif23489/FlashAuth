/*
  robot_face.ino — ROBI v2 (optimized flash)
  Arduino Nano + SSD1306 128x64 + LIS3DH + Buzzer pin 8 + Touch pin 2

  PROTOCOLE SÉRIE (Python → Arduino) :
    CMD:EMOTION      → affiche le visage + joue le son associé
    CMD:MOUTH:1      → visage bouche ouverte (animation parole)
    CMD:MOUTH:0      → visage bouche fermée  (animation parole)
    CMD:SOUND:EMOTION → joue uniquement le son (sans changer de visage)
    CMD:TIMER:p:mm:ss → cercle progressif timer
    CMD:TIMER:END     → fin timer, reprend visage normal

  PROTOCOLE SÉRIE (Arduino → Python) :
    EVT:TOUCH_SHORT  → toucher court
    EVT:TOUCH_LONG   → toucher long (>1s)
    EVT:LOVE         → toucher très long (>2s)
    EVT:TAP:N        → N taps rapides
    EVT:SHAKE        → secousse détectée
    EVT:SHAKE_HARD   → secousse violente
    READY            → boot terminé
*/

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_LIS3DH.h>
#include <Adafruit_Sensor.h>
#include <math.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define TOUCH_PIN 2
#define BUZZER 8

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
Adafruit_LIS3DH  lis = Adafruit_LIS3DH();

// ─── État ───────────────────────────────────────────────
unsigned long touchStart  = 0;
bool          touching    = false;
uint8_t       tapCount    = 0;
unsigned long lastTapTime = 0;
unsigned long lastBlink   = 0;
unsigned long lastAccel   = 0;
bool          busy        = false;
float         prevX=0, prevY=9.8, prevZ=0;
uint8_t       currentFace = 0;

// ─── État timer ─────────────────────────────────────────
bool   timerMode     = false;
int    timerProgress = 0;
char   timerText[6]  = "00:00";

// ─── Sons PROGMEM ───────────────────────────────────────
struct Note { uint8_t f; uint8_t d; };
#define HZ(hz) ((hz)/10)
#define DU(ms) ((ms)/10)

const Note SND_HAPPY[]    PROGMEM = {{HZ(880),DU(80)},{HZ(1100),DU(80)},{HZ(1320),DU(120)},{0,0}};
const Note SND_ANGRY[]    PROGMEM = {{HZ(220),DU(150)},{HZ(180),DU(150)},{HZ(140),DU(200)},{0,0}};
const Note SND_CUTE[]     PROGMEM = {{HZ(1600),DU(60)},{HZ(2000),DU(100)},{0,0}};
const Note SND_SURPRISE[] PROGMEM = {{HZ(600),DU(60)},{HZ(1200),DU(100)},{0,0}};
const Note SND_SAD[]      PROGMEM = {{HZ(600),DU(200)},{HZ(400),DU(200)},{0,0}};
const Note SND_DIZZY[]    PROGMEM = {{HZ(700),DU(80)},{HZ(500),DU(80)},{0,0}};
const Note SND_SMIRK[]    PROGMEM = {{HZ(1000),DU(50)},{HZ(1200),DU(80)},{0,0}};
const Note SND_LOVE[]     PROGMEM = {{HZ(1047),DU(100)},{HZ(1047),DU(150)},{0,0}};
const Note SND_BOOT[]     PROGMEM = {{HZ(600),DU(80)},{HZ(900),DU(80)},{HZ(1200),DU(150)},{0,0}};
const Note SND_RAGE[]     PROGMEM = {{HZ(150),DU(200)},{HZ(130),DU(200)},{0,0}};
const Note SND_SHY[]      PROGMEM = {{HZ(1400),DU(60)},{HZ(1000),DU(80)},{0,0}};
const Note SND_COOL[]     PROGMEM = {{HZ(800),DU(100)},{HZ(1000),DU(100)},{0,0}};
const Note SND_SCARED[]   PROGMEM = {{HZ(900),DU(40)},{HZ(700),DU(40)},{0,0}};
const Note SND_LAUGH[]    PROGMEM = {{HZ(1300),DU(60)},{HZ(1100),DU(60)},{0,0}};
const Note SND_CONFUSED[] PROGMEM = {{HZ(800),DU(80)},{HZ(750),DU(120)},{0,0}};
const Note SND_WINK[]     PROGMEM = {{HZ(1200),DU(50)},{0,0}};
const Note SND_CRY[]      PROGMEM = {{HZ(500),DU(200)},{HZ(400),DU(200)},{0,0}};
const Note SND_EXCITED[]  PROGMEM = {{HZ(1000),DU(60)},{HZ(1400),DU(60)},{HZ(1600),DU(100)},{0,0}};
const Note SND_SLEEP[]    PROGMEM = {{HZ(300),DU(200)},{HZ(250),DU(200)},{0,0}};

void playSound(const Note* tbl) {
  for (uint8_t i = 0; ; i++) {
    uint8_t f = pgm_read_byte(&tbl[i].f);
    uint8_t d = pgm_read_byte(&tbl[i].d);
    if (!f) break;
    tone(BUZZER, (uint16_t)f * 10);
    delay((uint16_t)d * 10 + 20);
  }
  noTone(BUZZER);
}

// ─── Faces IDs ──────────────────────────────────────────
enum Face : uint8_t {
  FACE_NORMAL=0, FACE_BLINK,
  FACE_HAPPY, FACE_ANGRY, FACE_CUTE, FACE_SURPRISE, FACE_SAD,
  FACE_DIZZY, FACE_SMIRK, FACE_LOVE, FACE_RAGE, FACE_SHY,
  FACE_COOL, FACE_SCARED, FACE_LAUGH, FACE_CONFUSED,
  FACE_WINK, FACE_CRY, FACE_EXCITED, FACE_SLEEP,
  FACE_MOUTH_OPEN, FACE_MOUTH_CLOSED,
  FACE_COUNT
};

// ─── Helpers dessin ──────────────────────────────────────
static void eyesFill(uint8_t r=5) {
  display.fillCircle(40,26,r,WHITE);
  display.fillCircle(88,26,r,WHITE);
}
static void mouthSmile() {
  display.drawLine(50,44,57,50,WHITE);
  display.drawLine(57,50,71,50,WHITE);
  display.drawLine(71,50,78,44,WHITE);
}
static void mouthFrown() {
  display.drawLine(50,50,57,44,WHITE);
  display.drawLine(57,44,71,44,WHITE);
  display.drawLine(71,44,78,50,WHITE);
}
static void mouthFlat() { display.drawLine(55,46,73,46,WHITE); }

// ─── Dessin visages ──────────────────────────────────────
void drawFace(uint8_t id) {
  display.clearDisplay();
  switch(id) {
    case FACE_NORMAL:      eyesFill();   mouthFlat();  break;
    case FACE_BLINK:
      display.drawLine(35,26,45,26,WHITE);
      display.drawLine(83,26,93,26,WHITE);
      mouthFlat(); break;
    case FACE_HAPPY:       eyesFill(6);  mouthSmile(); break;
    case FACE_ANGRY:
      eyesFill();
      display.drawLine(30,18,48,24,WHITE); display.drawLine(98,18,80,24,WHITE);
      mouthFrown(); break;
    case FACE_CUTE:
      eyesFill(8);
      display.fillCircle(43,23,2,BLACK); display.fillCircle(91,23,2,BLACK);
      display.drawLine(56,47,64,51,WHITE); display.drawLine(64,51,72,47,WHITE); break;
    case FACE_SURPRISE:
      eyesFill(6); display.drawCircle(64,48,7,WHITE); break;
    case FACE_SAD:
      display.fillCircle(40,28,5,WHITE); display.fillCircle(88,28,5,WHITE);
      mouthFrown(); display.fillCircle(46,36,2,WHITE); break;
    case FACE_DIZZY:
      display.drawLine(33,20,43,30,WHITE); display.drawLine(43,20,33,30,WHITE);
      display.drawLine(81,20,91,30,WHITE); display.drawLine(91,20,81,30,WHITE);
      display.drawLine(50,46,55,42,WHITE); display.drawLine(55,42,60,46,WHITE);
      display.drawLine(60,46,65,42,WHITE); display.drawLine(65,42,70,46,WHITE);
      display.drawLine(70,46,75,42,WHITE);
      display.fillCircle(20,26,2,WHITE);  display.fillCircle(108,26,2,WHITE); break;
    case FACE_SMIRK:
      eyesFill();
      display.drawLine(60,46,64,48,WHITE); display.drawLine(64,48,75,46,WHITE);
      display.drawLine(81,19,96,23,WHITE); break;
    case FACE_LOVE:
      display.fillCircle(37,24,4,WHITE); display.fillCircle(43,24,4,WHITE);
      display.fillTriangle(33,26,47,26,40,33,WHITE);
      display.fillCircle(85,24,4,WHITE); display.fillCircle(91,24,4,WHITE);
      display.fillTriangle(81,26,95,26,88,33,WHITE);
      mouthSmile(); break;
    case FACE_RAGE:
      display.drawLine(33,20,43,30,WHITE); display.drawLine(43,20,33,30,WHITE);
      display.drawLine(81,20,91,30,WHITE); display.drawLine(91,20,81,30,WHITE);
      display.drawLine(25,14,48,22,WHITE); display.drawLine(103,14,80,22,WHITE);
      mouthFrown();
      display.drawLine(10,10,20,18,WHITE); display.drawLine(118,10,108,18,WHITE); break;
    case FACE_SHY:
      eyesFill();
      display.fillCircle(42,27,2,BLACK); display.fillCircle(90,27,2,BLACK);
      display.drawLine(56,46,64,49,WHITE); display.drawLine(64,49,72,46,WHITE);
      display.fillCircle(30,34,3,WHITE);  display.fillCircle(98,34,3,WHITE);  break;
    case FACE_COOL:
      display.fillRect(28,20,22,12,WHITE); display.fillRect(78,20,22,12,WHITE);
      display.drawLine(50,26,78,26,WHITE);
      display.drawLine(55,46,64,50,WHITE); display.drawLine(64,50,73,46,WHITE); break;
    case FACE_SCARED:
      display.drawCircle(40,26,8,WHITE); display.drawCircle(88,26,8,WHITE);
      display.fillCircle(40,26,3,WHITE); display.fillCircle(88,26,3,WHITE);
      mouthFrown(); break;
    case FACE_LAUGH:
      display.drawLine(33,28,43,22,WHITE); display.drawLine(43,22,48,28,WHITE);
      display.drawLine(81,28,91,22,WHITE); display.drawLine(91,22,96,28,WHITE);
      mouthSmile(); display.fillRect(56,44,16,8,WHITE); break;
    case FACE_CONFUSED:
      eyesFill();
      display.fillCircle(88,26,5,BLACK); display.drawCircle(88,26,5,WHITE);
      display.drawLine(81,19,96,23,WHITE);
      display.drawLine(50,46,55,42,WHITE); display.drawLine(55,42,60,46,WHITE);
      display.drawLine(60,46,65,42,WHITE); display.drawLine(65,42,73,46,WHITE);
      display.setTextSize(1); display.setTextColor(WHITE);
      display.setCursor(108,20); display.print('?'); break;
    case FACE_WINK:
      eyesFill();
      display.drawLine(83,26,93,26,WHITE);
      display.drawLine(55,46,64,50,WHITE); display.drawLine(64,50,73,46,WHITE); break;
    case FACE_CRY:
      eyesFill(); mouthFrown();
      display.drawLine(38,32,36,42,WHITE); display.drawLine(90,32,88,42,WHITE);
      display.fillCircle(36,44,2,WHITE);   display.fillCircle(88,44,2,WHITE);  break;
    case FACE_EXCITED:
      display.drawLine(40,20,40,32,WHITE); display.drawLine(34,23,46,29,WHITE);
      display.drawLine(46,23,34,29,WHITE);
      display.drawLine(88,20,88,32,WHITE); display.drawLine(82,23,94,29,WHITE);
      display.drawLine(94,23,82,29,WHITE);
      mouthSmile(); break;
    case FACE_SLEEP:
      display.drawLine(33,28,43,24,WHITE); display.drawLine(43,24,48,28,WHITE);
      display.drawLine(81,28,91,24,WHITE); display.drawLine(91,24,96,28,WHITE);
      mouthFlat();
      display.setTextSize(1); display.setTextColor(WHITE);
      display.setCursor(95,10); display.print('z');
      display.setCursor(103,4); display.print('Z'); break;
    case FACE_MOUTH_OPEN:
      eyesFill(); display.drawCircle(64,47,6,WHITE); break;
    case FACE_MOUTH_CLOSED:
      eyesFill(); mouthFlat(); break;
  }
  display.display();
}

// ─── Timer circulaire ────────────────────────────────────
void drawTimerCircle(int progress, const char* text) {
  display.clearDisplay();
  const int cx=64, cy=32, r=28;
  display.drawCircle(cx, cy, r, WHITE);
  int top = -90;
  int end = top + map(progress, 0, 100, 0, 360);
  for (int i = top; i < end; i += 2) {
    float rad = (float)i * 0.017453293f;
    display.drawPixel(cx + (int)(r * cos(rad)),
                      cy + (int)(r * sin(rad)), WHITE);
  }
  display.setTextSize(2);
  display.setTextColor(WHITE);
  int tx = cx - (int)(strlen(text) * 6);
  display.setCursor(tx, cy - 8);
  display.print(text);
  display.display();
}

// ─── Table son ───────────────────────────────────────────
const Note* const SOUND_TABLE[] PROGMEM = {
  nullptr, nullptr,
  SND_HAPPY, SND_ANGRY, SND_CUTE, SND_SURPRISE, SND_SAD,
  SND_DIZZY, SND_SMIRK, SND_LOVE, SND_RAGE, SND_SHY,
  SND_COOL, SND_SCARED, SND_LAUGH, SND_CONFUSED,
  SND_WINK, SND_CRY, SND_EXCITED, SND_SLEEP,
  nullptr, nullptr,
};

void react(uint8_t faceId) {
  busy = true;
  currentFace = faceId;
  drawFace(faceId);
  const Note* snd = (const Note*)pgm_read_ptr(&SOUND_TABLE[faceId]);
  if (snd) playSound(snd);
  busy = false;
}

// ─── Table commandes série ───────────────────────────────
const char CMD_HAPPY[]    PROGMEM = "HAPPY";
const char CMD_ANGRY[]    PROGMEM = "ANGRY";
const char CMD_CUTE[]     PROGMEM = "CUTE";
const char CMD_SURPRISE[] PROGMEM = "SURPRISE";
const char CMD_SAD[]      PROGMEM = "SAD";
const char CMD_DIZZY[]    PROGMEM = "DIZZY";
const char CMD_SMIRK[]    PROGMEM = "SMIRK";
const char CMD_LOVE[]     PROGMEM = "LOVE";
const char CMD_RAGE[]     PROGMEM = "RAGE";
const char CMD_SHY[]      PROGMEM = "SHY";
const char CMD_COOL[]     PROGMEM = "COOL";
const char CMD_SCARED[]   PROGMEM = "SCARED";
const char CMD_LAUGH[]    PROGMEM = "LAUGH";
const char CMD_CONFUSED[] PROGMEM = "CONFUSED";
const char CMD_WINK[]     PROGMEM = "WINK";
const char CMD_CRY[]      PROGMEM = "CRY";
const char CMD_EXCITED[]  PROGMEM = "EXCITED";
const char CMD_SLEEP[]    PROGMEM = "SLEEP";
const char CMD_DEAD[]     PROGMEM = "DEAD";
const char CMD_HYPER[]    PROGMEM = "HYPER";
const char CMD_NORMAL[]   PROGMEM = "NORMAL";

struct CmdEntry { const char* name; uint8_t faceId; };
const CmdEntry CMD_TABLE[] PROGMEM = {
  {CMD_HAPPY,FACE_HAPPY},{CMD_ANGRY,FACE_ANGRY},{CMD_CUTE,FACE_CUTE},
  {CMD_SURPRISE,FACE_SURPRISE},{CMD_SAD,FACE_SAD},{CMD_DIZZY,FACE_DIZZY},
  {CMD_SMIRK,FACE_SMIRK},{CMD_LOVE,FACE_LOVE},{CMD_RAGE,FACE_RAGE},
  {CMD_SHY,FACE_SHY},{CMD_COOL,FACE_COOL},{CMD_SCARED,FACE_SCARED},
  {CMD_LAUGH,FACE_LAUGH},{CMD_CONFUSED,FACE_CONFUSED},{CMD_WINK,FACE_WINK},
  {CMD_CRY,FACE_CRY},{CMD_EXCITED,FACE_EXCITED},{CMD_SLEEP,FACE_SLEEP},
  {CMD_DEAD,FACE_ANGRY},{CMD_HYPER,FACE_EXCITED},{CMD_NORMAL,FACE_NORMAL},
};
#define CMD_COUNT (sizeof(CMD_TABLE)/sizeof(CmdEntry))

uint8_t faceFromName(const char* name) {
  for (uint8_t i = 0; i < CMD_COUNT; i++) {
    const char* nm = (const char*)pgm_read_ptr(&CMD_TABLE[i].name);
    if (!strcmp_P(name, nm))
      return pgm_read_byte(&CMD_TABLE[i].faceId);
  }
  return FACE_NORMAL;
}

// ─── Gestionnaire série ──────────────────────────────────
void handleSerial(String& s) {
  s.trim();
  if (!s.startsWith(F("CMD:"))) return;
  String payload = s.substring(4);

  if (payload.startsWith(F("MOUTH:"))) {
    drawFace(payload.charAt(6) == '1' ? FACE_MOUTH_OPEN : FACE_MOUTH_CLOSED);
    return;
  }

  if (payload.startsWith(F("TEXT:"))) {
    String content = payload.substring(5);
    int sep = content.indexOf('|');
    String l1 = sep >= 0 ? content.substring(0, sep) : content;
    String l2 = sep >= 0 ? content.substring(sep + 1) : "";
    display.clearDisplay();
    display.setTextColor(WHITE);
    display.setTextSize(2); display.setCursor(0,8);  display.print(l1);
    display.setTextSize(1); display.setCursor(0,48); display.print(l2);
    display.display();
    delay(3000);
    drawFace(currentFace ? currentFace : FACE_NORMAL);
    return;
  }

  if (payload.equals(F("TIMER:END"))) {
    timerMode = false;
    drawFace(currentFace ? currentFace : FACE_NORMAL);
    return;
  }

  if (payload.startsWith(F("TIMER:"))) {
    timerMode = true;
    String data = payload.substring(6);
    int p1 = data.indexOf(':');
    int p2 = data.indexOf(':', p1 + 1);
    if (p1 > 0 && p2 > 0) {
      timerProgress = data.substring(0, p1).toInt();
      snprintf(timerText, sizeof(timerText), "%s:%s",
               data.substring(p1+1, p2).c_str(),
               data.substring(p2+1).c_str());
    }
    drawTimerCircle(timerProgress, timerText);
    return;
  }

  payload.toUpperCase();
  uint8_t fid = faceFromName(payload.c_str());
  currentFace = fid;
  react(fid);
}

// ─── SETUP ───────────────────────────────────────────────
void setup() {
  Serial.begin(9600);
  pinMode(TOUCH_PIN, INPUT);
  pinMode(BUZZER, OUTPUT);
  Wire.begin();
  delay(150);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) while(1);
  if (!lis.begin(0x19)) {
    display.clearDisplay();
    display.setTextSize(1); display.setTextColor(WHITE);
    display.setCursor(0,0); display.println(F("LIS3DH err!"));
    display.display(); while(1);
  }
  lis.setRange(LIS3DH_RANGE_4_G);

  sensors_event_t ev;
  lis.getEvent(&ev);
  prevX=ev.acceleration.x; prevY=ev.acceleration.y; prevZ=ev.acceleration.z;

  lastBlink = millis();
  lastAccel = millis();
  currentFace = FACE_NORMAL;

  playSound(SND_BOOT);
  drawFace(FACE_NORMAL);
  Serial.println(F("READY"));
}

// ─── LOOP ────────────────────────────────────────────────
void loop() {
  int           t   = digitalRead(TOUCH_PIN);
  unsigned long now = millis();

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    handleSerial(cmd);
    return;
  }

  if (timerMode) return;

  if (t == HIGH && !touching) { touching = true; touchStart = now; }
  if (t == LOW  && touching)  {
    touching = false;
    unsigned long d = now - touchStart;
    if      (d > 2000) { react(FACE_LOVE); Serial.println(F("EVT:LOVE")); }
    else if (d > 1000) { react(FACE_CUTE); Serial.println(F("EVT:TOUCH_LONG")); }
    else if (d > 500)  { react(FACE_SHY);  Serial.println(F("EVT:TOUCH_SHORT")); }
    else               { tapCount++; lastTapTime = now; }
  }

  if (!busy && tapCount > 0 && (now - lastTapTime) > 400) {
    const uint8_t tapFaces[] = {
      FACE_SURPRISE, FACE_HAPPY, FACE_WINK,
      FACE_SMIRK,    FACE_LAUGH, FACE_ANGRY
    };
    uint8_t idx = tapCount <= 6 ? tapCount - 1 : 5;
    if (tapCount > 6) react(FACE_RAGE);
    else              react(tapFaces[idx]);
    Serial.print(F("EVT:TAP:")); Serial.println(tapCount);
    tapCount = 0;
  }

  if (!busy && (now - lastAccel) > 300) {
    lastAccel = now;
    sensors_event_t ev;
    lis.getEvent(&ev);
    float x=ev.acceleration.x, y=ev.acceleration.y, z=ev.acceleration.z;
    float dx=x-prevX, dy=y-prevY, dz=z-prevZ;
    prevX=x; prevY=y; prevZ=z;
    float ax=abs(dx), ay=abs(dy), az=abs(dz);
    if (ax>2||ay>2||az>2) {
      float total = ax+ay+az;
      if      (total > 20.0) { react(FACE_ANGRY);   Serial.println(F("EVT:SHAKE_HARD")); }
      else if (total > 12.0) { react(FACE_EXCITED);  Serial.println(F("EVT:SHAKE")); }
      else {
        if      (ax>=ay && ax>=az) react(dx>0 ? FACE_HAPPY   : FACE_ANGRY);
        else if (ay>=ax && ay>=az) react(dy>0 ? FACE_EXCITED : FACE_SCARED);
        else                       react(dz>0 ? FACE_DIZZY   : FACE_CONFUSED);
        Serial.println(F("EVT:MOVE"));
      }
    }
  }

  if (!busy && (now - lastBlink) > 5000) {
    drawFace(FACE_BLINK);
    delay(140);
    drawFace(currentFace ? currentFace : FACE_NORMAL);
    lastBlink = millis();
  }
}
