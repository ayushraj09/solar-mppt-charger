/*
  sweep_test.ino  -  data for poster Graph A and Graph C (no rheostat needed)
  -------------------------------------------------------------------------
  Use it with log_serial.py. Do NOT keep the Arduino Serial Monitor open at the same time.
  The battery must be connected (it is the load, and it powers the IR2104).

  Commands (type the letter in the logger window and press Enter):
    d   run the sweep: first one reading with the converter OFF (open-circuit
        voltage), then the duty cycle rises in 0.4 % steps every 0.25 s and each
        step prints panel voltage, current and power. Stops by itself at the end
        or when a safety limit is reached (about 30 s).
    x   stop the sweep (driver OFF)
    z   re-zero the current sensor (only with the converter OFF)

  Every data line is:  duty_pct,Vp,Ip,Pp,Vb
  Lines starting with # are messages, not data.

  Pins: A0 panel divider, A1 battery divider, A2 ACS712, D9 PWM, D8 IR2104 SD (HIGH = ON)
*/

// ============ COPY THESE FROM YOUR WORKING mppt_charger.ino ============
float VREF   = 4.83;
float VP_CAL = 1.010;
float VB_CAL = 1.020;
float I_CAL  = 1.000;
// =======================================================================

// safety limits
const float I_STOP  = 0.90;   // A, panel current
const float IB_STOP = 0.80;   // A, estimated battery/inductor current
const float VB_STOP = 14.8;   // V, battery
const int   DUTY_END = 490;   // about 96 %
const int   D_STEP   = 2;     // 0.4 % per step
const unsigned long STEP_MS = 250;

const uint8_t PIN_PWM = 9, PIN_SD = 8, PIN_VP = A0, PIN_VB = A1, PIN_IP = A2;
const float DIV_RATIO = (100.0 + 22.0) / 22.0;
const float ACS_SENS  = 0.185;
const int   PWM_TOP   = 511;

enum Mode { M_IDLE, M_SWEEP };
Mode mode = M_IDLE;
int duty = 0;
float acsOffset = 2.5, Vp = 0, Vb = 0, Ip = 0;
unsigned long tNext = 0;

void setDuty(int d) {
  duty = constrain(d, 0, PWM_TOP);
  if (duty == 0) { TCCR1A &= ~_BV(COM1A1); digitalWrite(PIN_PWM, LOW); }
  else           { TCCR1A |= _BV(COM1A1);  OCR1A = duty; }
}

float dutyPct() { return duty == 0 ? 0.0 : (duty + 1) * 100.0 / (PWM_TOP + 1); }

float readAvg(uint8_t pin, uint8_t n = 64) {
  analogRead(pin);
  uint32_t s = 0;
  for (uint8_t i = 0; i < n; i++) s += analogRead(pin);
  return (float)s / n;
}

float toV(float c) { return c * VREF / 1023.0; }

void measure() {
  Vp = toV(readAvg(PIN_VP)) * DIV_RATIO * VP_CAL;
  Vb = toV(readAvg(PIN_VB)) * DIV_RATIO * VB_CAL;
  Ip = (toV(readAvg(PIN_IP)) - acsOffset) / (ACS_SENS * VREF / 5.0) * I_CAL;
  if (Ip < 0) Ip = 0;
}

void printRow() {
  Serial.print(dutyPct(), 1); Serial.print(',');
  Serial.print(Vp, 2);        Serial.print(',');
  Serial.print(Ip, 3);        Serial.print(',');
  Serial.print(Vp * Ip, 2);   Serial.print(',');
  Serial.println(Vb, 2);
}

void driverOff() { setDuty(0); digitalWrite(PIN_SD, LOW); }

void stopAll(const __FlashStringHelper* why) {
  while (duty > 40) { setDuty(duty - 8); delay(10); }   // ramp down gently
  driverOff();
  mode = M_IDLE;
  Serial.print(F("# stopped: ")); Serial.println(why);
}

void zeroCurrent() {
  acsOffset = toV(readAvg(PIN_IP, 255));
  Serial.print(F("# current sensor zero = ")); Serial.print(acsOffset, 3);
  Serial.print(F(" V (should be about ")); Serial.print(VREF / 2, 2); Serial.println(F(" V)"));
}

void startSweep() {
  measure();                                   // driver is OFF here: Vp = open-circuit voltage
  if (Vb < 10.0) { Serial.println(F("# battery not detected (Vbat < 10 V). Connect the battery.")); return; }
  if (Vp < Vb + 2.0) { Serial.println(F("# panel voltage too low - wait for sun")); return; }
  printRow();                                  // first row: duty 0, open circuit
  digitalWrite(PIN_SD, HIGH);
  setDuty(0);
  delay(50);
  int d0 = (int)(0.80 * (Vb + 0.4) / Vp * (PWM_TOP + 1));   // start a bit before current begins
  setDuty(constrain(d0, 40, DUTY_END));
  Serial.println(F("# sweep running (about 30 s)..."));
  mode = M_SWEEP;
  tNext = millis() + STEP_MS;
}

void setup() {
  pinMode(PIN_SD, OUTPUT); digitalWrite(PIN_SD, LOW);
  pinMode(PIN_PWM, OUTPUT); digitalWrite(PIN_PWM, LOW);
  TCCR1A = _BV(WGM11);
  TCCR1B = _BV(WGM13) | _BV(WGM12) | _BV(CS10);
  ICR1 = PWM_TOP; OCR1A = 0;
  Serial.begin(115200);
  delay(1000);
  Serial.println(F("# sweep_test ready"));
  zeroCurrent();
  Serial.println(F("#COLS,duty_pct,Vp,Ip,Pp,Vb"));
  Serial.println(F("# commands: d = run sweep, x = stop, z = zero current"));
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'd') { if (mode == M_IDLE) startSweep(); }
    else if (c == 'x') { stopAll(F("by user")); }
    else if (c == 'z') { if (mode == M_IDLE) zeroCurrent(); else Serial.println(F("# stop first (x)")); }
  }

  if (mode == M_SWEEP && millis() >= tNext) {
    tNext = millis() + STEP_MS;
    measure();
    printRow();
    float ib = (Vb > 5.0) ? Vp * Ip * 0.9 / Vb : 0;
    if (Ip > I_STOP || ib > IB_STOP) { stopAll(F("current limit reached (normal in strong sun)")); return; }
    if (Vb > VB_STOP)                { stopAll(F("battery voltage limit")); return; }
    if (Vp < Vb + 0.5)               { stopAll(F("panel voltage fell to battery voltage")); return; }
    if (duty >= DUTY_END)            { stopAll(F("sweep finished")); return; }
    setDuty(duty + D_STEP);
  }
}
