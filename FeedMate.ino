#include <ESP32Servo.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Preferences.h>

// ================= PINS =================
const int PIN_BASE        = 32;  // green circle
const int PIN_UPPER_BASE  = 33;  // blue circle
const int PIN_BEHIND      = 25;  // purple circle
const int PIN_SPOON       = 26;  // red circle

const int PIN_STOP = 34;         // black button (not used when USE_BUTTONS = false)
const int PIN_ON   = 35;         // green button (not used when USE_BUTTONS = false)

const int PIN_TRIG = 27;
const int PIN_ECHO = 14;

const int PIN_THERMO = 2;

const int PRESSED = LOW;

// false = no physical buttons: control from the laptop by typing  go  and  stop
const bool USE_BUTTONS = false;

// ================= SETTINGS =================
const bool KEEP_FEEDING = true;
const bool USE_CAMERA = true;

const unsigned long PAUSE_BETWEEN_BITES = 8000;
const unsigned long MAX_WAIT_AT_MOUTH   = 6000;
const unsigned long WAIT_FOR_PERSON     = 15000;

const float PERSON_CM      = 20.0;
const float PERSON_TOL_CM  = 5.0;
const float SCAN_MAX_CM    = 60.0;
const float SLOW_DOWN_CM   = 15.0;
const float STOP_CM        = 10.0;
const float LEANED_BACK_CM = 30.0;

const int SCAN_FROM = 55;
const int SCAN_TO   = 125;
const int SCAN_STEP = 5;

const int  CENTER_TOLERANCE = 15;
const int  CAMERA_TURN_DIR  = 1;

const bool  USE_THERMOMETER = true;
const float MAX_FOOD_TEMP_C = 50.0;

const int SPEED_NORMAL = 15;
const int SPEED_SLOW   = 35;

// ================= JOINT SETUP =================
// index: 0 base (green), 1 upper base (blue), 2 behind spoon (purple), 3 spoon (red)
int CENTER[4] = { 90, 90, 160, 180 };  // your L-shape, spoon upright at 180
int DIR[4]    = {  1, -1,   1,  1 };   // blue flipped so + leans forward
//                 base  blue  purple  red
int JOINT_MIN[4] = {  10,   20,     0,      0 };
int JOINT_MAX[4] = { 170,  160,   180,    180 };

struct Pose { int base; int upperBase; int behind; int spoon; };
enum BiteResult { BITE_DONE, BITE_STOPPED, BITE_NOBODY };

const int PLATE_BASE = 30;

const int SPOON_HOLD = 0;    // spoon upright (= its CENTER, 180) at rest and while feeding
const int SCOOP_DIP  = 30;   // how far the spoon tips down to scoop (bigger = deeper)

const Pose REST = { 90, 0, 0, SPOON_HOLD };   // the L-shape
const Pose LOOK = { 90, 0, 0, SPOON_HOLD };

// These 3 are TAUGHT with the "save" commands and remembered after restart.
// The numbers here are only used until you save your own.
Pose PLATE_POSE  = { PLATE_BASE, 20, 10, 10 };   // spoon in the food
Pose LIFTED_POSE = { PLATE_BASE,  0,  0,  0 };   // spoon full, lifted up
Pose MOUTH_POSE  = { 90,         20,  0,  0 };   // spoon in front of the mouth

// ================= INTERNALS =================
Servo joints[4];
const int jointPins[4] = { PIN_BASE, PIN_UPPER_BASE, PIN_BEHIND, PIN_SPOON };
int current[4];

Preferences prefs;
OneWire oneWire(PIN_THERMO);
DallasTemperature thermo(&oneWire);

volatile bool stopRequested = false;
bool startRequested = false;
bool stoppedMidMove = false;
bool busy = false;
int personBase = 90;

unsigned long lastFaceMs = 0;
unsigned long lastCamMsgMs = 0;
int faceOffset = 0;
String pendingCmd = "";

void IRAM_ATTR onStopPressed() { stopRequested = true; }

void handleLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  if (line.charAt(0) == 'F' && (line.length() == 1 || line.charAt(1) == ' ')) {
    faceOffset = line.substring(1).toInt();
    lastFaceMs = lastCamMsgMs = millis();
    return;
  }
  if (line == "N") { lastCamMsgMs = millis(); return; }
  if (line == "stop") { stopRequested = true; return; }
  if (line == "go")   { startRequested = true; return; }
  if (busy) { Serial.println("Busy - command ignored"); return; }
  pendingCmd = line;
}

void pollSerial() {
  static String buf;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\r') continue;
    if (ch == '\n') { handleLine(buf); buf = ""; }
    else if (buf.length() < 40) buf += ch;
  }
}

bool cameraAlive()      { return lastCamMsgMs != 0 && millis() - lastCamMsgMs < 2000; }
bool cameraActive()     { return USE_CAMERA && cameraAlive(); }
bool cameraSeesPerson() { return !cameraActive() || (millis() - lastFaceMs < 600); }

void poseToRaw(const Pose& p, int raw[4]) {
  raw[0] = p.base;
  raw[1] = CENTER[1] + DIR[1] * p.upperBase;
  raw[2] = CENTER[2] + DIR[2] * p.behind;
  raw[3] = CENTER[3] + DIR[3] * p.spoon;
  for (int i = 0; i < 4; i++) raw[i] = constrain(raw[i], JOINT_MIN[i], JOINT_MAX[i]);
}

Pose currentPose() {
  Pose p;
  p.base      = current[0];
  p.upperBase = (current[1] - CENTER[1]) * DIR[1];
  p.behind    = (current[2] - CENTER[2]) * DIR[2];
  p.spoon     = (current[3] - CENTER[3]) * DIR[3];
  return p;
}

void writeJoint(int i, int angle) {
  current[i] = constrain(angle, JOINT_MIN[i], JOINT_MAX[i]);
  joints[i].write(current[i]);
}

bool stepToward(const int target[4]) {
  bool moved = false;
  for (int i = 0; i < 4; i++) {
    if (current[i] < target[i])      { writeJoint(i, current[i] + 1); moved = true; }
    else if (current[i] > target[i]) { writeJoint(i, current[i] - 1); moved = true; }
  }
  return moved;
}

bool waitWatching(unsigned long ms) {
  unsigned long start = millis();
  do {
    pollSerial();
    if (stopRequested) return false;
    delay(5);
  } while (millis() - start < ms);
  return true;
}

bool moveTo(const Pose& p, int msPerDegree) {
  int target[4];
  poseToRaw(p, target);
  while (true) {
    if (stopRequested) return false;
    if (!stepToward(target)) return true;
    if (!waitWatching(msPerDegree)) return false;
  }
}

// go up to the L-shape, turn the base, then go down (so it never sweeps low across the table)
bool travelTo(const Pose& p, int msPerDegree) {
  Pose up = REST;
  up.base = current[0];
  if (!moveTo(up, msPerDegree)) return false;
  up.base = p.base;
  if (!moveTo(up, msPerDegree)) return false;
  return moveTo(p, msPerDegree);
}

float readOnceCm() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);
  unsigned long us = pulseIn(PIN_ECHO, HIGH, 25000);
  if (us == 0) return -1;
  return us * 0.0343 / 2.0;
}

float readDistanceCm() {
  float r[3];
  for (int i = 0; i < 3; i++) { r[i] = readOnceCm(); pollSerial(); delay(10); }
  for (int i = 0; i < 2; i++)
    for (int j = 0; j < 2 - i; j++)
      if (r[j] > r[j + 1]) { float t = r[j]; r[j] = r[j + 1]; r[j + 1] = t; }
  return r[1];
}

float readFoodTempC() {
  thermo.requestTemperatures();
  return thermo.getTempCByIndex(0);
}

int scanForPerson() {
  Serial.println("Scanning for person...");
  if (USE_CAMERA && !cameraAlive())
    Serial.println("  WARNING: no camera data - using ultrasonic only");

  Pose look = LOOK;
  look.base = SCAN_FROM;
  if (!moveTo(look, SPEED_NORMAL)) return -2;

  int bestFace = -1;  float bestFaceDist = 9999;
  int bestAny  = -1;  float bestAnyDist  = 9999;

  for (int a = SCAN_FROM; a <= SCAN_TO; a += SCAN_STEP) {
    look.base = a;
    if (!moveTo(look, SPEED_NORMAL)) return -2;
    if (!waitWatching(350)) return -2;

    float d = readDistanceCm();
    bool face = cameraActive() && cameraSeesPerson();
    Serial.printf("  base %3d -> %6.1f cm %s\n", a, d, face ? "FACE" : "");

    if (d > 2 && d < SCAN_MAX_CM) {
      if (d < bestAnyDist) { bestAnyDist = d; bestAny = a; }
      if (face && d < bestFaceDist) { bestFaceDist = d; bestFace = a; }
    }
  }

  int found = cameraActive() ? bestFace : bestAny;
  if (found >= 0) Serial.printf("Person found at base %d\n", found);
  else            Serial.println("Nobody found in front of the robot");
  return found;
}

bool waitForPersonInPlace(Pose holdPose, bool turnBase) {
  unsigned long start = millis();
  unsigned long okSince = 0;
  unsigned long lastMsg = 0;

  while (millis() - start < WAIT_FOR_PERSON) {
    if (!waitWatching(60)) return false;

    bool face = cameraSeesPerson();

    if (cameraActive() && turnBase && face && abs(faceOffset) > CENTER_TOLERANCE) {
      holdPose.base = constrain(holdPose.base + (faceOffset > 0 ? 1 : -1) * CAMERA_TURN_DIR,
                                JOINT_MIN[0], JOINT_MAX[0]);
      personBase = holdPose.base;
      if (!moveTo(holdPose, SPEED_SLOW)) return false;
    }

    float d = readDistanceCm();
    bool inPlace = d > 0 && fabs(d - PERSON_CM) <= PERSON_TOL_CM && face;

    if (inPlace) {
      if (okSince == 0) okSince = millis();
      if (millis() - okSince >= 1000) { Serial.printf("Person in place (%.1f cm)\n", d); return true; }
    } else {
      okSince = 0;
      if (millis() - lastMsg > 1000) {
        lastMsg = millis();
        if (!face)                                       Serial.println("Can't see a face - please look at the robot");
        else if (d < 0 || d > PERSON_CM + PERSON_TOL_CM) Serial.printf("Please move closer (%.1f cm)\n", d);
        else if (d < PERSON_CM - PERSON_TOL_CM)          Serial.printf("Please move back (%.1f cm)\n", d);
      }
    }
  }
  Serial.println("Person didn't get into place in time");
  return false;
}

// moves slowly from LIFTED toward the saved MOUTH position, stopping early if the person is close
bool approachMouth() {
  Pose maxPose = MOUTH_POSE;
  maxPose.base = personBase;
  maxPose.spoon = SPOON_HOLD;          // spoon stays upright while feeding
  int target[4];
  poseToRaw(maxPose, target);

  while (true) {
    if (stopRequested) return false;
    float d = readDistanceCm();
    if (d > 0 && d <= STOP_CM) { Serial.printf("At mouth (%.1f cm)\n", d); return true; }
    if (!stepToward(target)) { Serial.println("Reached MOUTH position"); return true; }
    if (!waitWatching((d > 0 && d < SLOW_DOWN_CM) ? SPEED_SLOW * 2 : SPEED_SLOW)) return false;
  }
}

bool waitAtMouth() {
  unsigned long start = millis();
  if (!waitWatching(1500)) return false;
  while (millis() - start < MAX_WAIT_AT_MOUTH) {
    float d = readDistanceCm();
    if (d < 0 || d > LEANED_BACK_CM) { Serial.println("Person leaned back - returning"); return true; }
    if (!waitWatching(100)) return false;
  }
  return true;
}

BiteResult doOneBite() {
  if (!moveTo(REST, SPEED_NORMAL)) return BITE_STOPPED;

  int found = scanForPerson();
  if (found == -2) return BITE_STOPPED;
  if (found == -1) { moveTo(REST, SPEED_NORMAL); return BITE_NOBODY; }
  personBase = found;

  Pose facePerson = LOOK;
  facePerson.base = personBase;
  if (!moveTo(facePerson, SPEED_NORMAL)) return BITE_STOPPED;
  if (!waitForPersonInPlace(facePerson, true)) {
    moveTo(REST, SPEED_NORMAL);
    return stopRequested ? BITE_STOPPED : BITE_NOBODY;
  }

  Serial.println("Scooping");
  Pose abovePlate = PLATE_POSE;
  abovePlate.upperBase -= 10;                      // a little higher than the food
  abovePlate.spoon = SPOON_HOLD;                   // spoon upright on the way
  if (!travelTo(abovePlate, SPEED_NORMAL)) return BITE_STOPPED;

  Pose scoopDown = PLATE_POSE;                     // arm at your saved PLATE position
  scoopDown.spoon = SPOON_HOLD - SCOOP_DIP;        // spoon tips DOWN into the food
  if (!moveTo(scoopDown, SPEED_SLOW))      return BITE_STOPPED;

  Pose scoopUp = PLATE_POSE;
  scoopUp.spoon = SPOON_HOLD;                      // spoon tips back UP, holding the food
  if (!moveTo(scoopUp, SPEED_SLOW))        return BITE_STOPPED;

  Pose lifted = LIFTED_POSE;
  lifted.spoon = SPOON_HOLD;                       // keep the spoon upright while lifting
  if (!moveTo(lifted, SPEED_SLOW))         return BITE_STOPPED;

  Serial.println("Turning to person");
  Pose liftedAtPerson = lifted;
  liftedAtPerson.base = personBase;
  if (!moveTo(liftedAtPerson, SPEED_SLOW)) return BITE_STOPPED;

  if (!waitForPersonInPlace(liftedAtPerson, false)) {
    moveTo(REST, SPEED_SLOW);
    return stopRequested ? BITE_STOPPED : BITE_NOBODY;
  }

  Serial.println("Approaching mouth");
  if (!approachMouth()) return BITE_STOPPED;
  if (!waitAtMouth())   return BITE_STOPPED;

  Serial.println("Returning");
  if (!moveTo(liftedAtPerson, SPEED_SLOW)) return BITE_STOPPED;
  if (!moveTo(REST, SPEED_NORMAL))         return BITE_STOPPED;
  return BITE_DONE;
}

bool onPressed() {
  if (!USE_BUTTONS) {
    bool s = startRequested;
    startRequested = false;
    return s;
  }
  static int lastStable = !PRESSED;
  static int lastRead = !PRESSED;
  static unsigned long changedAt = 0;

  int now = digitalRead(PIN_ON);
  if (now != lastRead) { changedAt = millis(); lastRead = now; }
  if (millis() - changedAt > 30 && now != lastStable) {
    lastStable = now;
    if (now == PRESSED) return true;
  }
  return false;
}

void handleStop() {
  Serial.println("STOPPED. Type go to continue.");
  stoppedMidMove = true;
  while (USE_BUTTONS && digitalRead(PIN_STOP) == PRESSED) {
    pollSerial();
    delay(10);
  }
  delay(50);
  stopRequested = false;
}

bool foodTooHot() {
  if (!USE_THERMOMETER) return false;
  float t = readFoodTempC();
  if (t == DEVICE_DISCONNECTED_C) { Serial.println("Thermometer not found - skipping temp check"); return false; }
  Serial.printf("Food temperature: %.1f C\n", t);
  if (t > MAX_FOOD_TEMP_C) { Serial.println("Food too hot - not feeding yet"); return true; }
  return false;
}

// ---------- saving taught positions (kept after restart) ----------
void savePoses() {
  prefs.putBytes("plate",  &PLATE_POSE,  sizeof(Pose));
  prefs.putBytes("lifted", &LIFTED_POSE, sizeof(Pose));
  prefs.putBytes("mouth",  &MOUTH_POSE,  sizeof(Pose));
}

void loadPoses() {
  if (prefs.getBytesLength("plate")  == sizeof(Pose)) prefs.getBytes("plate",  &PLATE_POSE,  sizeof(Pose));
  if (prefs.getBytesLength("lifted") == sizeof(Pose)) prefs.getBytes("lifted", &LIFTED_POSE, sizeof(Pose));
  if (prefs.getBytesLength("mouth")  == sizeof(Pose)) prefs.getBytes("mouth",  &MOUTH_POSE,  sizeof(Pose));
}

void showPose(const char* name, const Pose& p) {
  Serial.printf("%-7s base %d, blue %d, purple %d, spoon %d\n", name, p.base, p.upperBase, p.behind, p.spoon);
}

void showPoses() {
  showPose("PLATE",  PLATE_POSE);
  showPose("LIFTED", LIFTED_POSE);
  showPose("MOUTH",  MOUTH_POSE);
}

void runCommand(String line) {
  if (line == "save plate")  { PLATE_POSE  = currentPose(); savePoses(); Serial.println("Saved PLATE position");  return; }
  if (line == "save lifted") { LIFTED_POSE = currentPose(); savePoses(); Serial.println("Saved LIFTED position"); return; }
  if (line == "save mouth")  { MOUTH_POSE  = currentPose(); savePoses(); Serial.println("Saved MOUTH position");  return; }
  if (line == "show") { showPoses(); return; }
  if (line == "rest") { moveTo(REST, SPEED_SLOW); Serial.println("At rest"); return; }
  if (line == "p") {
    Pose p = currentPose();
    Serial.printf("{ %d, %d, %d, %d }  // base, blue, purple, spoon\n", p.base, p.upperBase, p.behind, p.spoon);
    return;
  }
  if (line == "d")    { Serial.printf("Distance: %.1f cm\n", readDistanceCm()); return; }
  if (line == "scan") { int a = scanForPerson(); if (a >= 0) personBase = a; return; }
  if (line == "temp") { Serial.printf("Temp: %.1f C\n", readFoodTempC()); return; }
  if (line == "cam")  {
    Serial.printf("Camera %s, face %s, offset %d\n",
                  cameraAlive() ? "connected" : "NOT connected",
                  cameraSeesPerson() ? "seen" : "not seen", faceOffset);
    return;
  }

  char c = line.charAt(0);
  int value = line.substring(1).toInt();
  Pose p = currentPose();
  if      (c == 'b') p.base = value;
  else if (c == 's') p.upperBase = value;
  else if (c == 'e') p.behind = value;
  else if (c == 't') p.spoon = value;
  else { Serial.println("Commands: go, stop, b/s/e/t <value>, save plate, save lifted, save mouth, show, rest, d, scan, cam"); return; }

  moveTo(p, SPEED_SLOW);
  Pose now = currentPose();
  Serial.printf("{ %d, %d, %d, %d }  // base, blue, purple, spoon\n", now.base, now.upperBase, now.behind, now.spoon);
}

void setup() {
  Serial.begin(115200);

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  if (USE_BUTTONS) {
    pinMode(PIN_ON, INPUT);
    pinMode(PIN_STOP, INPUT);
    attachInterrupt(digitalPinToInterrupt(PIN_STOP), onStopPressed,
                    PRESSED == LOW ? FALLING : RISING);
  }

  prefs.begin("feedmate", false);
  loadPoses();

  thermo.begin();
  thermo.setResolution(10);

  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2);
  ESP32PWM::allocateTimer(3);

  int rest[4];
  poseToRaw(REST, rest);
  for (int i = 0; i < 4; i++) {
    joints[i].setPeriodHertz(50);
    joints[i].attach(jointPins[i], 500, 2400);
    writeJoint(i, rest[i]);
  }

  Serial.println("FeedMate ready. Type  go  to feed,  stop  to stop.");
  showPoses();
}

void loop() {
  pollSerial();
  if (stopRequested) handleStop();

  if (pendingCmd.length() > 0) {
    String cmd = pendingCmd;
    pendingCmd = "";
    busy = true;
    runCommand(cmd);
    busy = false;
  }

  if (onPressed()) {
    busy = true;
    if (stoppedMidMove) {
      Serial.println("Going back to rest first");
      stoppedMidMove = false;
      if (!moveTo(REST, SPEED_SLOW)) { busy = false; return; }
    }

    if (!foodTooHot()) {
      Serial.println("Feeding started");
      do {
        BiteResult r = doOneBite();
        if (r == BITE_STOPPED) break;
        if (r == BITE_NOBODY) {
          Serial.println("Nobody in place - feeding paused. Type go to try again.");
          break;
        }
        if (KEEP_FEEDING && !waitWatching(PAUSE_BETWEEN_BITES)) break;
      } while (KEEP_FEEDING);
      if (!stopRequested) Serial.println("Done. Type go for the next bite.");
      startRequested = false;
    }
    busy = false;
  }
}
