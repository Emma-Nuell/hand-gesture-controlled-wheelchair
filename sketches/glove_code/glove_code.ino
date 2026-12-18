// ============================================================
// GLOVE CONTROLLER v4 — Arduino Nano
//
// WHAT CHANGED FROM v3:
// Removed the Madgwick quaternion filter entirely.
// It was overkill for gesture detection and sometimes
// converged to the wrong orientation (the -175° bug).
//
// Now uses ACCELEROMETER-ONLY tilt angles + simple smoothing.
// The accelerometer measures gravity direction, which directly
// tells us how the hand is tilted. No complex math, no
// convergence issues, instant response.
//
// SENSOR ORIENTATION (confirmed by user testing):
//   Fingers DOWN → FORWARD
//   Fingers UP   → BACKWARD
//   Thumb UP     → LEFT
//   Thumb DOWN   → RIGHT
//   Hand flat    → STOP
// ============================================================

#include "Wire.h"
#include "I2Cdev.h"
#include "MPU6050.h"

MPU6050 mpu;

// Button Pins
int btnA = 7;
int btnB = 8;
int btnAv = 0;
int btnBv = 0;

// ============================================================
// DEBUG MODE — true = readable serial output for testing
//              false = command-only output for Bluetooth
// ============================================================
const bool DEBUG_MODE = true;
unsigned long lastDebugPrint = 0;
const unsigned long DEBUG_PRINT_INTERVAL = 400; // Print every 400ms

// Gesture output timing
const unsigned long GESTURE_SEND_INTERVAL = 80; // ~12 Hz
unsigned long lastGestureSend = 0;

// ============================================================
// WARMUP — Only 5 seconds needed (no filter to settle)
// ============================================================
const unsigned long WARMUP_TIME = 5000;
bool warmedUp = false;
unsigned long bootTime = 0;

// Zero offsets — captured after warmup
float pitchOffset = 0.0f;
float rollOffset  = 0.0f;

// ============================================================
// SMOOTHING — Low-pass filter on tilt angles
// 0.15 = very smooth (slow response, good for tremor)
// 0.3  = moderate
// 0.5  = responsive (more jitter)
// ============================================================
const float SMOOTH_FACTOR = 0.2f;
float smoothPitch = 0.0f;
float smoothRoll  = 0.0f;
bool firstReading = true;

// Gesture thresholds in degrees
const float TILT_THRESHOLD_FORWARD = 22.0f; // Slightly lowered
const float TILT_THRESHOLD_BACKWARD = 15.0f; // Lowered because bending wrist up is harder
const float TILT_THRESHOLD_LEFT = 20.0f;    // Moderately lowered
const float TILT_THRESHOLD_RIGHT = 25.0f;

// Central deadzone for STOP
const float TILT_THRESHOLD_STOP = 15.0f;

void setup() {
  Wire.begin();
  Serial.begin(9600);

  pinMode(btnA, INPUT_PULLUP);
  pinMode(btnB, INPUT_PULLUP);

  Serial.println("Initializing MPU6050...");
  mpu.initialize();

  if (mpu.testConnection()) {
    Serial.println("MPU6050 Online. Calibrating...");

    // Use 2G range for maximum tilt sensitivity
    // (8G was for dynamic motion — we don't need that for gestures)
    mpu.setFullScaleAccelRange(MPU6050_ACCEL_FS_2);
    mpu.setFullScaleGyroRange(MPU6050_GYRO_FS_250);

    // Hardware calibration removed because it causes boot-loops on some Nano clones
    // and is redundant since we capture pitchOffset/rollOffset manually.

    Serial.println("Sensor configured.");
    Serial.println(">>> Keep hand FLAT for 5 seconds... <<<");

    bootTime = millis();
  } else {
    Serial.println("Connection Error!");
    while(1);
  }
}

void loop() {
  // --- 1. READ RAW ACCELEROMETER ---
  int16_t axRaw, ayRaw, azRaw, gxRaw, gyRaw, gzRaw;
  mpu.getMotion6(&axRaw, &ayRaw, &azRaw, &gxRaw, &gyRaw, &gzRaw);

  // Convert to g-forces (2G range: 16384 LSB/g)
  float ax = (float)axRaw / 16384.0f;
  float ay = (float)ayRaw / 16384.0f;
  float az = (float)azRaw / 16384.0f;

  // --- 2. COMPUTE TILT ANGLES FROM GRAVITY ---
  // These are stable, instant, and don't drift
  // atan2 gives us the angle of the gravity vector
  float rawPitch = atan2(ax, sqrt(ay * ay + az * az)) * 180.0f / PI;
  float rawRoll  = atan2(-ay, sqrt(ax * ax + az * az)) * 180.0f / PI;

  // --- 3. APPLY SMOOTHING ---
  if (firstReading) {
    smoothPitch = rawPitch;
    smoothRoll  = rawRoll;
    firstReading = false;
  } else {
    smoothPitch = smoothPitch * (1.0f - SMOOTH_FACTOR) + rawPitch * SMOOTH_FACTOR;
    smoothRoll  = smoothRoll  * (1.0f - SMOOTH_FACTOR) + rawRoll  * SMOOTH_FACTOR;
  }

  // --- 4. WARMUP ---
  unsigned long elapsed = millis() - bootTime;

  if (!warmedUp) {
    if (elapsed >= WARMUP_TIME) {
      pitchOffset = smoothPitch;
      rollOffset  = smoothRoll;
      warmedUp = true;

      Serial.println();
      Serial.println(">>> READY! Gestures are now ACTIVE <<<");
      Serial.print(">>> Zero offset: Pitch=");
      Serial.print(pitchOffset, 1);
      Serial.print("  Roll=");
      Serial.println(rollOffset, 1);
    } else {
      // During warmup: send STOP only
      if (millis() - lastGestureSend >= GESTURE_SEND_INTERVAL) {
        lastGestureSend = millis();
        Serial.print("uos");
      }

      if (DEBUG_MODE && (millis() - lastDebugPrint >= DEBUG_PRINT_INTERVAL)) {
        lastDebugPrint = millis();
        Serial.println();
        Serial.print("  [WARMUP] ");
        Serial.print((WARMUP_TIME - elapsed) / 1000);
        Serial.print("s | Pitch: ");
        Serial.print(smoothPitch, 1);
        Serial.print("  Roll: ");
        Serial.println(smoothRoll, 1);
      }

      delay(20);
      return;
    }
  }

  // --- 5. APPLY ZERO OFFSET ---
  float correctedPitch = smoothPitch - pitchOffset;
  float correctedRoll  = smoothRoll  - rollOffset;

  // --- 6. CLASSIFY GESTURE ---
  char gesture = classifyGesture(correctedPitch, correctedRoll);

  // --- 7. SEND COMMAND ---
  if (millis() - lastGestureSend >= GESTURE_SEND_INTERVAL) {
    lastGestureSend = millis();

    if(!digitalRead(btnA)) {
      delay(50);
      if(!digitalRead(btnA)) btnAv = ~btnAv;
    }
    if(!digitalRead(btnB)) {
      delay(50);
      if(!digitalRead(btnB)) btnBv = ~btnBv;
    }

    Serial.print(btnAv == -1 ? "t" : "u");
    Serial.print(btnBv == -1 ? "m" : "o");
    Serial.print(gesture);
  }

  // --- 8. DEBUG OUTPUT ---
  if (DEBUG_MODE && (millis() - lastDebugPrint >= DEBUG_PRINT_INTERVAL)) {
    lastDebugPrint = millis();
    Serial.println();
    Serial.print("  [LIVE] P: ");
    Serial.print(correctedPitch, 1);
    Serial.print("  R: ");
    Serial.print(correctedRoll, 1);
    Serial.print("  => ");
    Serial.println(gestureName(gesture));
  }

  delay(20);
}

// ============================================================
// GESTURE CLASSIFICATION
//
// The accelerometer axes may map differently than the old
// Madgwick angles. After uploading, test each tilt on the
// Serial Monitor and verify the gesture names are correct.
//
// If FORWARD/BACKWARD are swapped: flip the roll signs below
// If LEFT/RIGHT are swapped: flip the pitch signs below
// ============================================================

char classifyGesture(float p, float r) {
  // STOP — hand roughly flat
  if (abs(p) < TILT_THRESHOLD_STOP && abs(r) < TILT_THRESHOLD_STOP) {
    return 's';
  }

  // Dominant axis wins
  float absP = abs(p);
  float absR = abs(r);

  if (absR >= absP) {
    // ROLL dominant → Forward or Backward
    if (r > TILT_THRESHOLD_FORWARD) {
      return 'a';  // FORWARD (fingers down)
    } else if (r < -TILT_THRESHOLD_BACKWARD) {
      return 'c';  // BACKWARD (fingers up)
    }
  } else {
    // PITCH dominant → Left or Right
    if (p < -TILT_THRESHOLD_LEFT) {
      return 'b';  // LEFT (thumb up)
    } else if (p > TILT_THRESHOLD_RIGHT) {
      return 'd';  // RIGHT (thumb down)
    }
  }

  return 's';
}

const char* gestureName(char g) {
  switch (g) {
    case 's': return "STOP";
    case 'a': return "FORWARD";
    case 'c': return "BACKWARD";
    case 'b': return "LEFT";
    case 'd': return "RIGHT";
    default:  return "???";
  }
}