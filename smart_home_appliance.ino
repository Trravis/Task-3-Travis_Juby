/*
 * ============================================================
 *  Project 4: Edge-Computing Smart Home Appliance
 *  DecodeLabs Industrial Training Kit — Batch 2026
 * ============================================================
 *
 *  Architecture:
 *    - PIR Motion Sensor  → Hardware ISR (RISING edge) → Smart Lighting
 *    - Gas/Smoke Sensor   → Analog polling + threshold  → Safety Override
 *    - Fault State        → Buzzer + Red LED (flashing) → System Lockdown
 *    - NO Relay           → Optocoupler isolated        → AC Load control
 *
 *  ISR Rules followed:
 *    [1] IRAM_ATTR         — ISR lives in fast internal RAM
 *    [2] No Serial.print() — avoids UART deadlock
 *    [3] No delay()        — avoids tick-timer freeze
 *    [4] No malloc()       — avoids heap lock / kernel panic
 *    [5] volatile flags    — defeats compiler register caching
 * ============================================================
 */

// ─── PIN DEFINITIONS ────────────────────────────────────────
#define PIR_PIN         18   // PIR signal → GPIO18 (interrupt-capable)
#define GAS_SENSOR_PIN  34   // MQ-2 / analog gas sensor → ADC pin (input only)
#define RELAY_PIN       26   // NO Relay control (through optocoupler)
#define LED_WHITE_PIN   27   // Smart lighting LED array (white)
#define LED_RED_PIN     25   // Fault indicator — Red LED
#define BUZZER_PIN      33   // Physical buzzer

// ─── THRESHOLDS & TIMING ────────────────────────────────────
#define GAS_DANGER_THRESHOLD   2500   // ADC raw value (0–4095). Tune for your sensor.
#define GAS_CONFIRM_WINDOW_MS  2000   // Time-bounded validation window (2 seconds)
#define LIGHT_AUTO_OFF_MS     10000   // Auto-off after motion: 10 seconds
#define PIR_DEBOUNCE_MS          50   // ISR debounce lockout window (>50ms per spec)
#define FLASH_INTERVAL_MS       300   // Red LED flash rate during fault

// ─── VOLATILE STATE FLAGS (shared between ISR and main loop) ─
volatile bool motionDetected      = false;   // Set by PIR ISR
volatile bool criticalFaultActive = false;   // Set by gas safety block

// ─── NON-VOLATILE STATE ─────────────────────────────────────
unsigned long lastPIRTriggerTime  = 0;   // Debounce timestamp
unsigned long lightOnTime         = 0;   // When lights were switched on
unsigned long gasAlertStartTime   = 0;   // Start of validation window
unsigned long lastFlashTime       = 0;   // LED flash timer
bool          lightsOn            = false;
bool          gasAlertPending     = false;   // Primary hazard seen, validating
bool          ledFlashState       = false;

// ============================================================
//  INTERRUPT SERVICE ROUTINE — PIR Motion Sensor
//  Triggered on RISING edge (motion detected signal goes HIGH)
//
//  This is the "Mission 1" ISR — event-driven smart lighting.
//  Keep it absolutely minimal: just set the flag and timestamp.
// ============================================================
void IRAM_ATTR pirMotionISR() {
  unsigned long now = millis();

  // Software debounce: ignore re-triggers within 50ms window
  if ((now - lastPIRTriggerTime) > PIR_DEBOUNCE_MS) {
    motionDetected    = true;
    lastPIRTriggerTime = now;
  }
}

// ============================================================
//  SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  Serial.println("=== DecodeLabs Project 4: Edge-Computing Smart Home ===");
  Serial.println("Initialising hardware...");

  // Output pins
  pinMode(RELAY_PIN,      OUTPUT);
  pinMode(LED_WHITE_PIN,  OUTPUT);
  pinMode(LED_RED_PIN,    OUTPUT);
  pinMode(BUZZER_PIN,     OUTPUT);

  // Input pins
  // INPUT_PULLUP prevents floating-state phantom triggers on PIR
  pinMode(PIR_PIN,        INPUT_PULLUP);
  // GAS_SENSOR_PIN is ADC — no pinMode needed on ESP32 for analog read
  //   but explicitly set it
  pinMode(GAS_SENSOR_PIN, INPUT);

  // Safe initial state — relay OFF (Normally Open = load disconnected)
  digitalWrite(RELAY_PIN,     LOW);
  digitalWrite(LED_WHITE_PIN, LOW);
  digitalWrite(LED_RED_PIN,   LOW);
  digitalWrite(BUZZER_PIN,    LOW);

  // Attach hardware interrupt to PIR pin — RISING edge only
  // RISING = when motion signal transitions LOW → HIGH
  attachInterrupt(digitalPinToInterrupt(PIR_PIN), pirMotionISR, RISING);

  Serial.println("Hardware interrupt attached to PIR on GPIO " + String(PIR_PIN));
  Serial.println("System ready. Entering main event loop.");
  Serial.println("-----------------------------------------------");
}

// ============================================================
//  MAIN LOOP — Background execution (lower priority than ISR)
//  Handles:
//    1. Motion flag → lighting control
//    2. Gas/smoke ADC polling → safety override with validation
//    3. Fault state → buzzer + LED flash lockdown
//    4. [Stress Test] CPU-intensive background task
// ============================================================
void loop() {

  // ── CRITICAL SAFETY CHECK FIRST ────────────────────────────
  // If a fault is already active, go straight to fault handler.
  // Nothing else runs. This is the ABORT STATE.
  if (criticalFaultActive) {
    handleFaultState();
    return;  // Skip all other logic — system is locked
  }

  // ── MISSION 2: GAS / SMOKE SENSOR POLLING ──────────────────
  // We poll the ADC every loop cycle. If it crosses the danger
  // threshold, we open a time-bounded validation window and
  // cross-reference with a re-read before locking down.
  // This is the "Multi-sensor Safety Gate" principle.
  checkGasSensor();

  // ── MISSION 1: PIR MOTION → SMART LIGHTING ─────────────────
  // The ISR already set the flag. We handle it here in the
  // main loop (never do GPIO writes inside ISR if avoidable).
  if (motionDetected) {
    motionDetected = false;  // Clear the flag immediately

    if (!lightsOn) {
      Serial.println("[PIR] Motion detected — switching lights ON");
      digitalWrite(LED_WHITE_PIN, HIGH);
      digitalWrite(RELAY_PIN,     HIGH);   // Energise NO relay → load ON
      lightsOn    = true;
      lightOnTime = millis();
    } else {
      // Motion while lights already on → reset the auto-off timer
      lightOnTime = millis();
      Serial.println("[PIR] Motion re-detected — auto-off timer reset");
    }
  }

  // ── AUTO-OFF: lights off after inactivity ──────────────────
  if (lightsOn && (millis() - lightOnTime > LIGHT_AUTO_OFF_MS)) {
    Serial.println("[LIGHTING] No motion for 10s — switching lights OFF");
    digitalWrite(LED_WHITE_PIN, LOW);
    digitalWrite(RELAY_PIN,     LOW);   // De-energise relay → load OFF (fail-safe)
    lightsOn = false;
  }

  // ── CPU STRESS (Validation Protocol per project spec) ──────
  // Uncomment the block below to saturate the CPU with floating-
  // point operations and prove the ISR still fires with zero lag.
  /*
  float stressResult = 0.0;
  for (int i = 0; i < 5000; i++) {
    stressResult += exp((float)i / 1000.0);
  }
  // Result is intentionally unused — this is just CPU burn
  (void)stressResult;
  */
}

// ============================================================
//  GAS SENSOR SAFETY LOGIC
//  "Trust, but validate" — Multi-sensor Safety Gate pattern:
//    1. Primary hazard detected (ADC > threshold)
//    2. Open a 2-second time-bounded validation window
//    3. Re-read the sensor at end of window
//    4. If still above threshold → Execute Lockdown
//    5. If false spike → Log Transient Fault, continue
// ============================================================
void checkGasSensor() {
  int gasLevel = analogRead(GAS_SENSOR_PIN);  // 0 – 4095 on ESP32

  if (!gasAlertPending) {
    // ── Stage 1: Primary Hazard Detection ──────────────────
    if (gasLevel > GAS_DANGER_THRESHOLD) {
      gasAlertPending  = true;
      gasAlertStartTime = millis();
      Serial.println("[GAS] ⚠ Primary hazard detected! ADC=" + String(gasLevel));
      Serial.println("[GAS] Opening " + String(GAS_CONFIRM_WINDOW_MS) + "ms validation window...");
    }
  } else {
    // ── Stage 2: Time-bounded Validation Window active ─────
    if (millis() - gasAlertStartTime >= GAS_CONFIRM_WINDOW_MS) {
      // Window has elapsed — re-read the sensor
      int confirmRead = analogRead(GAS_SENSOR_PIN);
      Serial.println("[GAS] Validation read: ADC=" + String(confirmRead));

      if (confirmRead > GAS_DANGER_THRESHOLD) {
        // ── Stage 3: CONFIRMED → Execute Lockdown ──────────
        Serial.println("[GAS] ✖ HAZARD CONFIRMED — Executing safety lockdown!");
        executeSafetyLockdown();
      } else {
        // ── Stage 4: Transient spike → Log and continue ────
        Serial.println("[GAS] Transient fault logged. Spike cleared. Resuming normal ops.");
        gasAlertPending = false;
      }
    }
  }
}

// ============================================================
//  SAFETY LOCKDOWN — called once when hazard is confirmed
//  Preempts all background tasks, kills lighting, seizes system.
//  Sets criticalFaultActive — main loop enters permanent fault state.
// ============================================================
void executeSafetyLockdown() {
  // Kill all normal outputs FIRST
  digitalWrite(LED_WHITE_PIN, LOW);    // Lights OFF — terminate lighting sequence
  digitalWrite(RELAY_PIN,     LOW);    // Relay OFF — de-energise load (fail-safe)
  lightsOn           = false;
  gasAlertPending    = false;

  // Set the fault flag — main loop will enter lockdown
  criticalFaultActive = true;

  Serial.println("========================================");
  Serial.println("  !!  CRITICAL FAULT STATE ACTIVE  !!");
  Serial.println("  Standard operations SUSPENDED.");
  Serial.println("  Buzzer + Red LED alarm engaged.");
  Serial.println("========================================");
}

// ============================================================
//  FAULT STATE HANDLER — called every loop() cycle when locked
//  Provides unignorable audio-visual feedback:
//    - Physical buzzer: ON
//    - Red LED: flashing at FLASH_INTERVAL_MS rate
//  System stays in this state until manually reset / power cycle.
//  (No automatic exit — safety systems must require human intervention)
// ============================================================
void handleFaultState() {
  // Buzzer stays ON continuously
  digitalWrite(BUZZER_PIN, HIGH);

  // Red LED flashes at defined interval (non-blocking, no delay())
  if (millis() - lastFlashTime >= FLASH_INTERVAL_MS) {
    ledFlashState  = !ledFlashState;
    digitalWrite(LED_RED_PIN, ledFlashState ? HIGH : LOW);
    lastFlashTime  = millis();
  }

  // Ensure relay and white LED stay OFF
  digitalWrite(RELAY_PIN,     LOW);
  digitalWrite(LED_WHITE_PIN, LOW);
}
