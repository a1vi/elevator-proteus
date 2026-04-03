#include <LiquidCrystal.h>
#include <Stepper.h>

// --- LCD ---
LiquidCrystal lcd(7, 6, 5, 4, 3, 2);

// --- Direct stepper pins ---
#define IN1 A0
#define IN2 A1
#define IN3 A2
#define IN4 A3

// --- Stepper config ---
const int stepsPerRevolution = 2048;
const int STEPS_PER_FLOOR    = 512;

Stepper elevatorStepper(stepsPerRevolution, IN1, IN2, IN3, IN4);

// --- Button/LED pins (shared) ---
const int BTN_FLOOR[]  = {8, 9, 10, 11};  // G, 2, 3, 4
const int BTN_UP       = 12;
const int BTN_DOWN     = 13;
const int TOTAL_FLOORS = 4;

// --- Timing ---
const unsigned long FLOOR_DISPLAY_MS  = 800;
const unsigned long TRAVEL_PER_FLOOR  = 800;
const unsigned long DOOR_OPEN_MS      = 1500;
const unsigned long DOOR_CLOSE_MS     = 500;
const unsigned long DIRECTION_TIMEOUT = 6000;
const unsigned long FLOOR_SEL_TIMEOUT = 3000;
const unsigned long BLINK_INTERVAL    = 300;  // Blink every 300ms

// --- Floor names ---
const char* FLOOR_NAME[] = {"Ground", "2nd Floor", "3rd Floor", "4th Floor"};

// --- State ---
int  currentFloor = 0;
long totalSteps   = 0;
bool ledOn[4]     = {false, false, false, false};  // Latched requests

// ---------------------------------------------------------------------------
// LED Control
// ---------------------------------------------------------------------------
void driveLEDHigh(int floor) {
  pinMode(BTN_FLOOR[floor], OUTPUT);
  digitalWrite(BTN_FLOOR[floor], HIGH);
}

void driveLEDLow(int floor) {
  pinMode(BTN_FLOOR[floor], OUTPUT);
  digitalWrite(BTN_FLOOR[floor], LOW);
  pinMode(BTN_FLOOR[floor], INPUT);
}

// Turn all LEDs off
void allLEDsOff() {
  for (int i = 0; i < TOTAL_FLOORS; i++) driveLEDLow(i);
}

// Blink the current floor LED continuously for given duration
// While blinking, also checks for button presses and returns pressed index
int blinkCurrentFloor(int floor, unsigned long duration) {
  unsigned long start   = millis();
  unsigned long lastBlink = millis();
  bool blinkState = false;
  int pressed = -1;

  while (millis() - start < duration) {
    // Blink logic
    if (millis() - lastBlink >= BLINK_INTERVAL) {
      blinkState = !blinkState;
      lastBlink  = millis();

      if (blinkState) {
        driveLEDHigh(floor);
      } else {
        driveLEDLow(floor);
        // Briefly check buttons when LED is off (pin is INPUT)
        for (int i = 0; i < TOTAL_FLOORS; i++) {
          if (i != floor && digitalRead(BTN_FLOOR[i]) == HIGH) {
            if (!ledOn[i]) {
              ledOn[i] = true;
              driveLEDHigh(i);  // Light up requested floor
              delay(50);
              driveLEDLow(i);
              Serial.print("[LED] Request latched: ");
              Serial.println(FLOOR_NAME[i]);
            }
            if (pressed == -1) pressed = i;
          }
        }
      }
    }
    delay(10);
  }

  // Leave LED off after blinking ends
  driveLEDLow(floor);
  return pressed;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
void lcdPrint(const char* line1, const char* line2 = "") {
  lcd.clear();
  lcd.setCursor(0, 0); lcd.print(line1);
  lcd.setCursor(0, 1); lcd.print(line2);
}

bool btnPressed(int pin) {
  pinMode(pin, INPUT);
  return digitalRead(pin) == HIGH;
}

void stepperOff() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW); digitalWrite(IN4, LOW);
}

// ---------------------------------------------------------------------------
// Stepper Move
// ---------------------------------------------------------------------------
void stepperMove(long steps) {
  if (steps == 0) return;

  totalSteps += steps;

  Serial.print("[STEPPER] Move: ");
  Serial.print(steps);
  Serial.print(" steps | Total Pos: ");
  Serial.println(totalSteps);

  elevatorStepper.step(steps);
  stepperOff();
}

// ---------------------------------------------------------------------------
// Door cycle — blink current floor LED while door is open
// ---------------------------------------------------------------------------
void doorCycle(int* extraQueue, int& extraCount) {
  extraCount = 0;
  lcdPrint("  Door Open");
  Serial.println("[DOOR] Opening...");

  unsigned long open = millis();
  unsigned long lastBlink = millis();
  bool blinkState = false;

  while (millis() - open < DOOR_OPEN_MS) {
    // Blink current floor LED
    if (millis() - lastBlink >= BLINK_INTERVAL) {
      blinkState = !blinkState;
      lastBlink  = millis();
      if (blinkState) {
        driveLEDHigh(currentFloor);
      } else {
        driveLEDLow(currentFloor);
      }
    }

    // Check other floor buttons
    for (int i = 0; i < TOTAL_FLOORS; i++) {
      if (btnPressed(BTN_FLOOR[i]) && i != currentFloor && extraCount < 3) {
        bool found = false;
        for (int j = 0; j < extraCount; j++) if (extraQueue[j] == i) { found = true; break; }
        if (!found) {
          extraQueue[extraCount++] = i;
          ledOn[i] = true;
          driveLEDHigh(i);
          Serial.print("[DOOR] Queued + LED ON: ");
          Serial.println(FLOOR_NAME[i]);
        }
      }
    }
    delay(10);
  }

  // Stop blinking, turn off current floor LED
  driveLEDLow(currentFloor);

  lcdPrint("  Door Closed");
  Serial.println("[DOOR] Closing...");
  delay(DOOR_CLOSE_MS);
}

// ---------------------------------------------------------------------------
// Move Logic
// ---------------------------------------------------------------------------
void moveTo(int target) {
  if (target == currentFloor) return;

  int dir = (target > currentFloor) ? 1 : -1;
  const char* dirStr = (dir > 0) ? "UP" : "DOWN";

  Serial.print("[ELEVATOR] ");
  Serial.print(dirStr);
  Serial.print(": ");
  Serial.print(FLOOR_NAME[currentFloor]);
  Serial.print(" -> ");
  Serial.println(FLOOR_NAME[target]);

  while (currentFloor != target) {
    char buf[16];
    snprintf(buf, sizeof(buf), " %s  [%c]", dirStr,
             currentFloor == 0 ? 'G' : '0' + currentFloor + 1);
    lcdPrint(" Traveling...", buf);

    delay(TRAVEL_PER_FLOOR);

    int nextFloor = currentFloor + dir;
    long stepsToMove;

    if (nextFloor == 0) {
      stepsToMove = -totalSteps;
    } else {
      stepsToMove = (long)dir * STEPS_PER_FLOOR;
    }

    stepperMove(stepsToMove);
    currentFloor = nextFloor;

    // Turn off latched LED when we arrive at requested floor
    if (ledOn[currentFloor]) {
      ledOn[currentFloor] = false;
      driveLEDLow(currentFloor);
      Serial.print("[LED OFF] Arrived at: ");
      Serial.println(FLOOR_NAME[currentFloor]);
    }

    Serial.print("[ELEVATOR] Now at: ");
    Serial.println(FLOOR_NAME[currentFloor]);
  }

  if (currentFloor == 0) {
    totalSteps = 0;
    Serial.println("[STATUS] Zero-Position Verified at Ground.");
  }

  int extraQueue[3];
  int extraCount = 0;
  doorCycle(extraQueue, extraCount);

  for (int i = 0; i < extraCount; i++) moveTo(extraQueue[i]);
}

// ---------------------------------------------------------------------------
// Interaction Loops
// ---------------------------------------------------------------------------
int waitForFloorButton(int excludeFloor, unsigned long ms) {
  unsigned long start = millis();
  while (millis() - start < ms) {
    for (int i = 0; i < TOTAL_FLOORS; i++) {
      if (i != excludeFloor && btnPressed(BTN_FLOOR[i])) {
        ledOn[i] = true;
        driveLEDHigh(i);  // Latch LED on when floor selected
        Serial.print("[LED ON] Selected: ");
        Serial.println(FLOOR_NAME[i]);
        return i;
      }
    }
  }
  return -1;
}

bool waitForDirection() {
  bool canUp   = (currentFloor < TOTAL_FLOORS - 1);
  bool canDown = (currentFloor > 0);
  char dirLine[16];
  if (canUp && canDown)   snprintf(dirLine, sizeof(dirLine), "  UP    DOWN");
  else if (canUp)         snprintf(dirLine, sizeof(dirLine), "    UP");
  else                    snprintf(dirLine, sizeof(dirLine), "   DOWN");

  lcdPrint("    Select:", dirLine);

  // Blink current floor LED while waiting for direction
  unsigned long start     = millis();
  unsigned long lastBlink = millis();
  bool blinkState = false;

  while (millis() - start < DIRECTION_TIMEOUT) {
    if (millis() - lastBlink >= BLINK_INTERVAL) {
      blinkState = !blinkState;
      lastBlink  = millis();
      if (blinkState) {
        driveLEDHigh(currentFloor);
      } else {
        driveLEDLow(currentFloor);
      }
    }

    if (canUp   && btnPressed(BTN_UP))   { driveLEDLow(currentFloor); return true;  }
    if (canDown && btnPressed(BTN_DOWN)) { driveLEDLow(currentFloor); return true;  }
    delay(10);
  }

  driveLEDLow(currentFloor);
  return false;
}

// ---------------------------------------------------------------------------
// Setup & Main Loop
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(9600);
  elevatorStepper.setSpeed(15);

  lcd.begin(16, 2);
  lcd.clear();

  for (int i = 0; i < TOTAL_FLOORS; i++) {
    pinMode(BTN_FLOOR[i], INPUT);
  }
  pinMode(BTN_UP,   INPUT);
  pinMode(BTN_DOWN, INPUT);

  pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);

  stepperOff();
  allLEDsOff();

  currentFloor = 0;
  totalSteps   = 0;

  // Blink Ground LED on startup to show system ready
  for (int i = 0; i < 3; i++) {
    driveLEDHigh(0); delay(200);
    driveLEDLow(0);  delay(200);
  }

  Serial.println("========================================");
  Serial.println(" ELEVATOR SYSTEM INITIALIZED");
  Serial.println(" Current Floor: Ground (Pos: 0)");
  Serial.println("========================================");
}

void loop() {
  lcdPrint(" Current Floor:", FLOOR_NAME[currentFloor]);
  Serial.print("[STATUS] Floor: ");
  Serial.print(FLOOR_NAME[currentFloor]);
  Serial.print(" | Step Pos: ");
  Serial.println(totalSteps);

  delay(FLOOR_DISPLAY_MS);

  if (!waitForDirection()) {
    return;
  }

  int extraQueue[3];
  int extraCount = 0;
  doorCycle(extraQueue, extraCount);

  lcdPrint(" Select Floor:", "G   2   3   4");
  int destination = waitForFloorButton(currentFloor, FLOOR_SEL_TIMEOUT);

  if (destination != -1) {
    moveTo(destination);
  }
}