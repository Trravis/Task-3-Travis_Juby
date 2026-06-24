# Project 4 — Edge-Computing Smart Home Appliance
**DecodeLabs IoT Industrial Training Kit | Batch 2026**

---

## Overview

This project implements a deterministic, fail-safe embedded system on the **ESP32** that demonstrates two core edge-computing concepts:

1. **Event-driven convenience** — a PIR motion sensor controls a smart lighting relay using a hardware ISR (no polling).
2. **Absolute preemption for safety** — an analog gas/smoke sensor triggers an irreversible system lockdown when a confirmed hazard is detected.

---

## Hardware Connections

| Component | ESP32 Pin | Notes |
|---|---|---|
| PIR Sensor (Signal) | GPIO 18 | INPUT_PULLUP, RISING interrupt |
| Gas Sensor (Analog) | GPIO 34 | ADC input-only pin |
| NO Relay | GPIO 26 | Via optocoupler — JD-VCC jumper removed |
| White LED (Lights) | GPIO 27 | Smart lighting array |
| Red LED (Fault) | GPIO 25 | Fault indicator |
| Buzzer | GPIO 33 | Continuous tone during fault |

> **Important:** Remove the JD-VCC jumper on the relay module. This achieves full optical isolation between the 3.3V ESP32 logic domain and the relay coil, preventing inductive back-EMF spikes from causing erratic resets.

---

## System Architecture

```
                    ┌─────────────────────────────────┐
  PIR (RISING) ────▶│  Hardware ISR (IRAM_ATTR)       │
                    │  Sets: motionDetected = true     │
                    └──────────────┬──────────────────┘
                                   ▼
                    ┌─────────────────────────────────┐
                    │         MAIN LOOP               │
                    │                                 │
  Gas Sensor ──────▶│  checkGasSensor()               │
  (ADC poll)        │    Stage 1: Threshold crossed?  │
                    │    Stage 2: 2s validation window │
                    │    Stage 3: Confirmed → Lockdown │
                    │    Stage 4: Transient → Log      │
                    │                                 │
                    │  Motion flag? → Lights ON/OFF   │
                    │  10s no motion? → Auto-off      │
                    │                                 │
                    │  criticalFaultActive?           │
                    │    → handleFaultState()         │
                    │    → Buzzer ON, Red LED flash   │
                    │    → All normal ops BLOCKED     │
                    └─────────────────────────────────┘
```

---

## Key Design Decisions

### 1. Why `IRAM_ATTR` on the ISR?
The ESP32 normally fetches code from flash memory, which can introduce non-deterministic cache-miss latency spikes. Marking the ISR with `IRAM_ATTR` forces the linker to place that function in fast internal SRAM, guaranteeing sub-microsecond deterministic execution regardless of flash cache state.

### 2. Why `volatile` on shared flags?
The C compiler aggressively caches variables in CPU registers as an optimization. Since `motionDetected` and `criticalFaultActive` are written by the ISR and read by `loop()`, the compiler has no way to know they can change asynchronously. Without `volatile`, the main loop would forever read a stale register value and never see the ISR's update. `volatile` forces a direct memory fetch on every read.

### 3. Why a Normally Open (NO) relay?
A NO relay defaults to OFF when de-energised. If the ESP32 loses power, crashes, or panics, the relay coil loses current, the mechanical spring physically breaks the circuit, and the AC load goes dead automatically. This is fail-safe by design — the system fails into a safe state without any software intervention required.

### 4. Why a 2-second validation window for gas detection?
A single ADC spike is not a reliable basis for an irreversible system lockdown. Industrial safety systems use a time-bounded cross-validation window to distinguish genuine sustained hazards from transient electrical noise or sensor glitches. This prevents costly false-positive shutdowns while still responding to real danger within 2 seconds.

### 5. Why no `delay()` or `Serial.print()` inside the ISR?
- `delay()` relies on the system tick timer (`SysTick`), which is disabled while inside an ISR. Calling it causes an infinite freeze.
- `Serial.print()` uses UART hardware buffers. If the buffer is full, the function blocks indefinitely, causing a permanent deadlock of the processing core.
- `malloc()` uses global heap locks that are not thread-safe inside interrupt context and cause an immediate kernel panic.

---

## Test / Validation Protocol

### Mission 1 — PIR Smart Lighting
1. Upload the sketch and open Serial Monitor at 115200 baud.
2. Wave your hand in front of the PIR sensor.
3. Expected: `[PIR] Motion detected — switching lights ON` appears immediately. White LED and relay activate.
4. Stay still for 10 seconds.
5. Expected: `[LIGHTING] No motion for 10s — switching lights OFF`.

### Mission 2 — Gas Safety Override
1. Adjust `GAS_DANGER_THRESHOLD` for your sensor's baseline. Read `analogRead(34)` in normal air first.
2. Expose the gas sensor to a hazard source (lighter gas, isopropyl alcohol fumes — **careful**).
3. Expected sequence:
   - `[GAS] ⚠ Primary hazard detected! ADC=XXXX`
   - `[GAS] Opening 2000ms validation window...`
   - `[GAS] ✖ HAZARD CONFIRMED — Executing safety lockdown!`
   - Red LED begins flashing, buzzer sounds continuously.
   - White LED and relay turn off immediately.
4. Only a power cycle resets the system (intentional — requires human intervention).

### CPU Stress Test (Determinism Proof)
1. Uncomment the stress loop block in `loop()`.
2. Repeat Mission 2.
3. The gas sensor lockdown must still trigger instantly, proving the hardware interrupt preempts the CPU-intensive background calculation with zero lag.

---

## File Structure

```
Project4/
├── smart_home_appliance.ino   ← Main Arduino sketch
└── README.md                  ← This file
```

---

## Skills Demonstrated
- Hardware Interrupt Service Routines (ISRs) with `IRAM_ATTR`
- Volatile shared memory between ISR and main execution context
- Multi-sensor edge logic with time-bounded validation gates
- Industrial safety fail-safes (NO relay, lockdown abort state)
- Non-blocking LED flash using `millis()` (no `delay()`)
- Electrical isolation between logic and high-voltage domains
