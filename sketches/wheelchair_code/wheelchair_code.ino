// ============================================================
// WHEELCHAIR RECEIVER v3 — ESP32
// Receives gesture commands via UART2 (Bluetooth DX-BT24)
// Drives two JGA25-370 motors via TB6612FNG
//
// v3 CHANGES:
// - FIX 1: Startup BT sync (flush + wait for first valid data)
// - FIX 2: Gentle arc turns instead of aggressive pivots
// - FIX 3: Slow speed + drift trim for wheel misalignment
// ============================================================

// --- Motor A (Left Motor) Pins ---
const int AIN1 = 25;
const int AIN2 = 26;
const int PWMA = 32;

// --- Motor B (Right Motor) Pins ---
const int BIN1 = 27;
const int BIN2 = 14;
const int PWMB = 33;

// --- Speed Settings ---
// ============================================================
// DRIFT TRIM — Compensates for wheel misalignment
//
// If the chair drifts RIGHT when going forward:
//   → Increase TRIM_LEFT (slows left motor) or decrease TRIM_RIGHT
//   → OR set DRIFT_TRIM to a small negative value like -10
//
// If the chair drifts LEFT when going forward:
//   → Increase TRIM_RIGHT (slows right motor) or decrease TRIM_LEFT
//   → OR set DRIFT_TRIM to a small positive value like +10
//
// Start with DRIFT_TRIM = 0, test forward, then adjust ±5 at a time
// ============================================================
const int DRIFT_TRIM = 10;  // Positive = slow right motor, Negative = slow left motor

const int STRAIGHT_SPEED = 180;  // Slower speed for forward/backward (was 200)
                                  // Slower = more predictable with misaligned wheels
const int TURN_SPEED     = 180;  // Speed for the FASTER wheel during a turn
const int TURN_SLOW      = 50;   // Speed for the SLOWER wheel during a turn
                                  // This makes gentle arcs instead of 360° pivots

const int RAMP_STEP     = 3;
const int RAMP_INTERVAL = 20;

int currentSpeedA = 0;
int currentSpeedB = 0;
int targetSpeedA  = 0;
int targetSpeedB  = 0;

unsigned long lastRampTime = 0;

// --- Safety Watchdog ---
const unsigned long WATCHDOG_TIMEOUT = 600;
unsigned long lastCommandTime = 0;

// --- Debounce ---
char lastExecutedCmd = 's';
char pendingCmd      = 's';
int  cmdCount        = 0;
const int DEBOUNCE_THRESHOLD = 3;

// --- Debug ---
unsigned long lastDebugPrint = 0;
const unsigned long DEBUG_INTERVAL = 500;

// --- Bluetooth Startup Sync ---
bool btSynced = false;

void setup() {
  // Force all pins LOW immediately
  pinMode(AIN1, OUTPUT); digitalWrite(AIN1, LOW);
  pinMode(AIN2, OUTPUT); digitalWrite(AIN2, LOW);
  pinMode(PWMA, OUTPUT); analogWrite(PWMA, 0);

  pinMode(BIN1, OUTPUT); digitalWrite(BIN1, LOW);
  pinMode(BIN2, OUTPUT); digitalWrite(BIN2, LOW);
  pinMode(PWMB, OUTPUT); analogWrite(PWMB, 0);

  Serial.begin(115200);
  Serial2.begin(9600, SERIAL_8N1, 16, 17);

  // ============================================================
  // FIX 1: Bluetooth startup sync
  // Wait 2 seconds for BT24 module to initialize and pair,
  // then flush any garbage bytes from the buffer.
  // This prevents the "first boot doesn't work" problem.
  // ============================================================
  Serial.println("=================================");
  Serial.println("Wheelchair Receiver v3.0");
  Serial.println("Waiting for Bluetooth sync...");

  delay(2000);  // Give BT24 module time to pair

  // Flush any garbage that accumulated during BT pairing
  while (Serial2.available()) {
    Serial2.read();
  }

  lastCommandTime = millis();
  Serial.println("Bluetooth buffer flushed.");
  Serial.println("Listening for gestures...");
  Serial.println("=================================");
}

void loop() {
  // --- 1. READ BLUETOOTH DATA ---
  if (Serial2.available()) {
    char cmd = Serial2.read();

    // Flush stale bytes — keep only the latest
    while (Serial2.available() > 2) {
      Serial2.read();
    }

    // Filter out button chars and noise
    if (cmd == 'u' || cmd == 'o' || cmd == 't' || cmd == 'm' ||
        cmd == '\n' || cmd == '\r' || (byte)cmd == 0xFF) {
      // Even filtered chars prove BT is alive — mark as synced
      if (!btSynced) {
        btSynced = true;
        Serial.println(">> Bluetooth SYNCED — receiving data!");
      }
      lastCommandTime = millis();  // Reset watchdog even for filtered chars
      return;
    }

    // Valid gesture character received
    if (!btSynced) {
      btSynced = true;
      Serial.println(">> Bluetooth SYNCED — receiving data!");
    }

    lastCommandTime = millis();

    // --- DEBOUNCE ---
    if (cmd == pendingCmd) {
      cmdCount++;
    } else {
      pendingCmd = cmd;
      cmdCount = 1;
    }

    if (cmdCount >= DEBOUNCE_THRESHOLD && cmd != lastExecutedCmd) {
      lastExecutedCmd = cmd;
      Serial.print(">> EXECUTE: ");
      Serial.println(commandName(lastExecutedCmd));
      executeCommand(lastExecutedCmd);
    }
  }

  // --- 2. SAFETY WATCHDOG ---
  if (millis() - lastCommandTime > WATCHDOG_TIMEOUT) {
    if (lastExecutedCmd != 's') {
      Serial.println("!! WATCHDOG: No signal — STOPPING");
      lastExecutedCmd = 's';
      pendingCmd = 's';
      cmdCount = 0;
      executeCommand('s');
    }
  }

  // --- 3. SPEED RAMPING ---
  if (millis() - lastRampTime >= RAMP_INTERVAL) {
    lastRampTime = millis();
    currentSpeedA = rampToward(currentSpeedA, targetSpeedA, RAMP_STEP);
    currentSpeedB = rampToward(currentSpeedB, targetSpeedB, RAMP_STEP);
    analogWrite(PWMA, currentSpeedA);
    analogWrite(PWMB, currentSpeedB);
  }

  // --- 4. DEBUG OUTPUT ---
  if (millis() - lastDebugPrint >= DEBUG_INTERVAL) {
    lastDebugPrint = millis();
    Serial.print("State: ");
    Serial.print(commandName(lastExecutedCmd));
    Serial.print(" | A:");
    Serial.print(currentSpeedA);
    Serial.print(" B:");
    Serial.print(currentSpeedB);
    Serial.print(" | BT:");
    Serial.print(btSynced ? "OK" : "WAIT");
    Serial.print(" | ");
    Serial.print(millis() - lastCommandTime);
    Serial.println("ms ago");
  }
}

// --- COMMAND EXECUTION ---
void executeCommand(char cmd) {
  switch (cmd) {
    case 's': stopMotors(); break;
    case 'a': moveForward(); break;
    case 'c': moveBackward(); break;
    case 'b': turnLeft(); break;
    case 'd': turnRight(); break;
    default:  stopMotors(); break;
  }
}

// ============================================================
// DIFFERENTIAL STEERING
//
// FIX 2: Turns are now GENTLE ARCS, not aggressive pivots.
// Old: both wheels spinning opposite directions = 360° spin
// New: one wheel fast + one wheel slow = gentle arc turn
//
// FIX 3: DRIFT_TRIM compensates for wheel misalignment.
// Applied to forward/backward only (turns don't need it).
// ============================================================

void moveForward() {
  digitalWrite(AIN1, HIGH); digitalWrite(AIN2, LOW);
  digitalWrite(BIN1, HIGH); digitalWrite(BIN2, LOW);

  // Apply drift trim to compensate for misaligned wheels
  int speedA = STRAIGHT_SPEED;
  int speedB = STRAIGHT_SPEED;

  if (DRIFT_TRIM > 0) {
    // Chair drifts left → slow right motor
    speedB = STRAIGHT_SPEED - DRIFT_TRIM;
  } else if (DRIFT_TRIM < 0) {
    // Chair drifts right → slow left motor
    speedA = STRAIGHT_SPEED + DRIFT_TRIM; // TRIM is negative so this subtracts
  }

  targetSpeedA = constrain(speedA, 0, 255);
  targetSpeedB = constrain(speedB, 0, 255);
}

void moveBackward() {
  digitalWrite(AIN1, LOW); digitalWrite(AIN2, HIGH);
  digitalWrite(BIN1, LOW); digitalWrite(BIN2, HIGH);

  int speedA = STRAIGHT_SPEED;
  int speedB = STRAIGHT_SPEED;

  // Drift trim works in reverse when going backward
  if (DRIFT_TRIM > 0) {
    speedB = STRAIGHT_SPEED - DRIFT_TRIM;
  } else if (DRIFT_TRIM < 0) {
    speedA = STRAIGHT_SPEED + DRIFT_TRIM;
  }

  targetSpeedA = constrain(speedA, 0, 255);
  targetSpeedB = constrain(speedB, 0, 255);
}

void turnLeft() {
  // GENTLE ARC: left wheel slow, right wheel fast
  // Both wheels go FORWARD but at different speeds
  // This gives a controlled arc instead of a wild 360° spin
  digitalWrite(AIN1, HIGH); digitalWrite(AIN2, LOW);  // Left: forward (slow)
  digitalWrite(BIN1, HIGH); digitalWrite(BIN2, LOW);   // Right: forward (fast)
  targetSpeedA = TURN_SLOW;
  targetSpeedB = TURN_SPEED;
}

void turnRight() {
  // GENTLE ARC: right wheel slow, left wheel fast
  digitalWrite(AIN1, HIGH); digitalWrite(AIN2, LOW);   // Left: forward (fast)
  digitalWrite(BIN1, HIGH); digitalWrite(BIN2, LOW);  // Right: forward (slow)
  targetSpeedA = TURN_SPEED;
  targetSpeedB = TURN_SLOW;
}

void stopMotors() {
  digitalWrite(AIN1, LOW); digitalWrite(AIN2, LOW);
  digitalWrite(BIN1, LOW); digitalWrite(BIN2, LOW);
  targetSpeedA = 0;
  targetSpeedB = 0;
  currentSpeedA = 0;
  currentSpeedB = 0;
  analogWrite(PWMA, 0);
  analogWrite(PWMB, 0);
}

// --- HELPERS ---
int rampToward(int current, int target, int step) {
  if (current < target) {
    current += step;
    if (current > target) current = target;
  } else if (current > target) {
    current -= step;
    if (current < target) current = target;
  }
  return current;
}

const char* commandName(char cmd) {
  switch (cmd) {
    case 's': return "STOP";
    case 'a': return "FORWARD";
    case 'c': return "BACKWARD";
    case 'b': return "LEFT";
    case 'd': return "RIGHT";
    default:  return "UNKNOWN";
  }
}