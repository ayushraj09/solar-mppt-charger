/*
  mppt_logger.ino - same MPPT charger, but prints CSV data for poster Graph B
  ---------------------------------------------------------------------------
  Identical charging logic to mppt_charger.ino. Only the printing changed:
  one data line every 0.5 s:  Vp,Ip,Pp,Vb,Ib,duty_pct,state
  Use it with log_serial.py. Lines starting with # are messages.
  Synchronous buck: Q1 (high side) + Q2 (low side) IRF540N driven by an IR2104,
  2 x 150 uH CDRH104R in series, output diode D3 to a 12 V lead-acid battery.
  Maximum power point tracking with Perturb & Observe. Status goes to the
  Serial Monitor only (115200 baud).

  Wiring (Arduino Uno):
    A0  <- panel voltage divider   (100k top / 22k bottom), top on ACS712 IP-
    A1  <- battery voltage divider (100k top / 22k bottom), top on battery +
    A2  <- ACS712 OUT  (sensor VCC on 5V, GND on GND)
    D9  -> IR2104 IN   (10k from IN to GND)
    D8  -> IR2104 SD   (SD is active-LOW: HIGH = driver ON; 10k from SD to GND)
    IR2104 LO (pin 5) -> 22R -> Q2 gate (10k gate to GND)

  Serial Monitor: 115200 baud. One status line every second.
  Type  s  + Enter to stop the charger,  r  + Enter to restart it.
*/

// ============ COPY THESE FROM YOUR WORKING mppt_charger.ino ============
float VREF   = 4.83;                // Uno 5V pin, measured with a multimeter
float VP_CAL = 1.010;               // panel voltage fix   = multimeter / sketch
float VB_CAL = 1.020;               // battery voltage fix = multimeter / sketch
float I_CAL  = 1.000;               // current fix         = multimeter / sketch

const float IP_MAX = 0.60;          // A, panel-side current limit   (first run; 1.00 once I_CAL is calibrated)
const float IB_MAX = 0.50;          // A, battery/inductor limit     (first run; 0.80 once I_CAL is calibrated)
// ============================================================================

// ---- pins ----
const uint8_t PIN_PWM = 9;          // OC1A -> IR2104 IN
const uint8_t PIN_SD  = 8;          // IR2104 SD: HIGH = driver ON, LOW = OFF
const uint8_t PIN_VP  = A0;
const uint8_t PIN_VB  = A1;
const uint8_t PIN_IP  = A2;

// ---- sensors ----
const float DIV_RATIO = (100.0 + 22.0) / 22.0;   // 5.545
const float ACS_SENS  = 0.185;                   // ACS712-05B, V per A at a 5.00 V supply (scaled by VREF)

// ---- PWM ----
const int PWM_TOP  = 511;           // 16 MHz / 512 = 31.25 kHz
const int DUTY_MIN = 20;            // about 4 %
const int DUTY_MAX = 490;           // about 96 %
const int STEP     = 2;             // MPPT step (0.4 % duty)

// ---- battery (12 V lead-acid) ----
const float V_ABS      = 14.4;      // absorption voltage
const float V_FLOAT    = 13.6;      // float voltage
const float V_OVER     = 15.0;      // stop above this (must last 1 s, so noise cannot trip it)
const float V_MIN_BAT  = 10.0;      // below this: no battery / IR2104 cannot run
const float V_REBULK   = 12.7;      // float -> bulk again below this
const float I_TAPER    = 0.20;      // A: absorption ends below this battery current
const float V_HEADROOM = 2.0;       // panel must be this much above the battery to start

// ---- timing (ms) ----
const unsigned long LOOP_MS        = 200;
const unsigned long PRINT_MS       = 500;
const unsigned long START_DELAY_MS = 3000;
const unsigned long LOWCUR_STOP_MS = 15000;
const unsigned long TAPER_MS       = 60000UL;     // demo value; 600000 (10 min) for real use
const unsigned long ABS_MAX_MS     = 7200000UL;   // 2 hours

enum State { ST_WAIT, ST_BULK, ST_ABSORB, ST_FLOAT, ST_FAULT, ST_STOP };

State state = ST_WAIT;
int   duty = 0, dir = 1, overCount = 0;
float Vp = 0, Vb = 0, Ip = 0, Pp = 0, lastP = 0, Ib = 0;
float acsOffset = 2.5;
bool  sensorFault = false;
unsigned long tLoop = 0, tPrint = 0, tState = 0, tReady = 0, tLowCur = 0, tTaper = 0,
              tLowBat = 0, tOver = 0, tRebulk = 0;

// ------------------------------ helpers ------------------------------
void setDuty(int d) {
  d = constrain(d, 0, PWM_TOP);
  duty = d;
  if (d == 0) {                         // disconnect the pin so there is no tiny pulse at 0
    TCCR1A &= ~_BV(COM1A1);
    digitalWrite(PIN_PWM, LOW);
  } else {
    TCCR1A |= _BV(COM1A1);
    OCR1A = d;
  }
}

void pwmBegin() {
  pinMode(PIN_PWM, OUTPUT);
  digitalWrite(PIN_PWM, LOW);
  TCCR1A = _BV(WGM11);                  // fast PWM mode 14, TOP = ICR1
  TCCR1B = _BV(WGM13) | _BV(WGM12) | _BV(CS10);
  ICR1 = PWM_TOP;
  OCR1A = 0;
}

float readAvg(uint8_t pin, uint8_t n = 64) {
  analogRead(pin);                      // throw away first reading after switching channel
  uint32_t s = 0;
  for (uint8_t i = 0; i < n; i++) s += analogRead(pin);
  return (float)s / n;
}

float adcToVolts(float counts) { return counts * VREF / 1023.0; }

void readSensors() {
  Vp = adcToVolts(readAvg(PIN_VP)) * DIV_RATIO * VP_CAL;
  Vb = adcToVolts(readAvg(PIN_VB)) * DIV_RATIO * VB_CAL;
  float vAcs = adcToVolts(readAvg(PIN_IP));
  if (state == ST_WAIT && fabs(vAcs - acsOffset) < 0.05)      // follow slow drift while idle
    acsOffset += 0.02 * (vAcs - acsOffset);
  Ip = (vAcs - acsOffset) / (ACS_SENS * VREF / 5.0) * I_CAL;
  if (Ip < 0) Ip = 0;
  Pp = Vp * Ip;
  Ib = (Vb > 1.0) ? (Pp * 0.9 / Vb) : 0;                      // estimated battery current (safe side)
}

void driverOff() {
  setDuty(0);
  digitalWrite(PIN_SD, LOW);
}

void goState(State s) {
  state = s;
  tState = millis();
  tLowCur = tTaper = tLowBat = tOver = tRebulk = 0;
}

void stopTo(State s) {
  driverOff();
  tReady = 0;
  goState(s);
}

void startConverter() {
  setDuty(0);
  digitalWrite(PIN_SD, HIGH);           // driver ON; LO holds Q2 on so the bootstrap capacitor charges
  delay(50);
  int d0 = (int)(0.85 * (Vb + 0.5) / Vp * (PWM_TOP + 1));    // a little below where current starts
  setDuty(constrain(d0, DUTY_MIN, DUTY_MAX));
  dir = 1;
  lastP = 0;
  goState(Vb >= 13.4 ? ST_FLOAT : ST_BULK);
}

const char* stateName() {
  switch (state) {
    case ST_WAIT:   return "WAIT";
    case ST_BULK:   return "BULK";
    case ST_ABSORB: return "ABSORB";
    case ST_FLOAT:  return "FLOAT";
    case ST_STOP:   return "STOPPED";
    default:        return "FAULT";
  }
}

void printStatus() {
  Serial.print(Vp, 2); Serial.print(',');
  Serial.print(Ip, 3); Serial.print(',');
  Serial.print(Pp, 2); Serial.print(',');
  Serial.print(Vb, 2); Serial.print(',');
  Serial.print(Ib, 3); Serial.print(',');
  Serial.print(duty == 0 ? 0.0 : (duty + 1) * 100.0 / (PWM_TOP + 1), 1); Serial.print(',');
  Serial.println(stateName());
}

void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 's') { stopTo(ST_STOP); Serial.println(F("# Charger stopped. Type r to restart.")); }
    else if (c == 'r') { stopTo(ST_WAIT); Serial.println(F("# Charger restarting.")); }
  }
}

// ------------------------------ setup ------------------------------
void setup() {
  pinMode(PIN_SD, OUTPUT);
  digitalWrite(PIN_SD, LOW);            // driver OFF first
  pwmBegin();
  Serial.begin(115200);
  Serial.println(F("# MPPT charger starting..."));
  delay(1500);

  float v = adcToVolts(readAvg(PIN_IP, 255));                 // converter is off: current is zero
  acsOffset = v;
  Serial.print(F("# ACS712 zero voltage: ")); Serial.print(v, 3);
  Serial.print(F(" V (should be about ")); Serial.print(VREF / 2.0, 2); Serial.println(F(" V)"));
  if (v < 0.46 * VREF || v > 0.54 * VREF) {
    sensorFault = true;
    state = ST_FAULT;
    Serial.println(F("# ACS712 ERROR - check A2 wiring. Charger will not start."));
  }
  Serial.println(F("# Commands: s = stop, r = restart"));
  Serial.println(F("#COLS,Vp,Ip,Pp,Vb,Ib,duty_pct,state"));
}

// ------------------------------ main loop ------------------------------
void loop() {
  handleSerial();
  unsigned long now = millis();
  if (now - tLoop < LOOP_MS) return;
  tLoop = now;

  readSensors();

  // over-voltage must last 5 loops (1 s) so a noisy reading cannot trip it
  if (Vb > V_OVER) { if (++overCount >= 5 && state != ST_FAULT) stopTo(ST_FAULT); }
  else overCount = 0;
  if (sensorFault) { driverOff(); state = ST_FAULT; }

  switch (state) {

    case ST_STOP:
      break;

    case ST_WAIT:
      if (Vb >= V_MIN_BAT && Vb < V_OVER && Vp > Vb + V_HEADROOM) {
        if (tReady == 0) tReady = now;
        if (now - tReady > START_DELAY_MS) startConverter();
      } else {
        tReady = 0;
      }
      break;

    case ST_FAULT:
      if (!sensorFault && Vb < V_OVER - 1.0) {
        if (tOver == 0) tOver = now;
        if (now - tOver > 5000) stopTo(ST_WAIT);
      } else {
        tOver = 0;
      }
      break;

    default: {                                                  // BULK, ABSORB, FLOAT
      if (Vp < Vb + 1.0) {                                      // panel too weak
        setDuty(duty - 8);
        if (tLowBat == 0) tLowBat = now;
        if (now - tLowBat > 5000) { stopTo(ST_WAIT); break; }
      } else {
        tLowBat = 0;
      }
      if (Ip < 0.03) {                                          // no useful current for a while
        if (tLowCur == 0) tLowCur = now;
        if (now - tLowCur > LOWCUR_STOP_MS) { stopTo(ST_WAIT); break; }
      } else {
        tLowCur = 0;
      }

      if (Ip > IP_MAX || Ib > IB_MAX) {                         // current limit
        setDuty(duty - 6);
        break;
      }

      if (state == ST_BULK) {
        if (Vb >= V_ABS - 0.1) { goState(ST_ABSORB); break; }
        if (Ip < 0.05) {
          setDuty(min(duty + STEP, DUTY_MAX));                  // no power yet: creep up
        } else {
          float dP = Pp - lastP;                                // Perturb & Observe
          if (fabs(dP) > 0.05 && dP < 0) dir = -dir;
          int d = duty + dir * STEP;
          if (d >= DUTY_MAX) { d = DUTY_MAX; dir = -1; }
          if (d <= DUTY_MIN) { d = DUTY_MIN; dir = 1; }
          setDuty(d);
          lastP = Pp;
        }
      } else {                                                  // ABSORB / FLOAT: hold a voltage
        float target = (state == ST_ABSORB) ? V_ABS : V_FLOAT;
        float err = target - Vb;
        if (fabs(err) > 0.03) setDuty(constrain(duty + constrain((int)(err * 20), -6, 6), DUTY_MIN, DUTY_MAX));

        if (state == ST_ABSORB) {
          if (Ib < I_TAPER) { if (tTaper == 0) tTaper = now; } else tTaper = 0;
          if ((tTaper && now - tTaper > TAPER_MS) || (now - tState > ABS_MAX_MS)) goState(ST_FLOAT);
        } else {
          if (Vb < V_REBULK) {
            if (tRebulk == 0) tRebulk = now;
            if (now - tRebulk > 10000) { goState(ST_BULK); lastP = 0; dir = 1; }
          } else {
            tRebulk = 0;
          }
        }
      }
    }
  }

  if (now - tPrint >= PRINT_MS) {
    tPrint = now;
    printStatus();
  }
}
