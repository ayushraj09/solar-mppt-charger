/*
  Bench test sketch - Arduino Uno
  -------------------------------
  Use this for Stages 2 to 6 of the build guide. It does NOT run the MPPT
  algorithm. It only reads the three sensors and lets YOU control the PWM
  duty cycle from the Serial Monitor.

  Serial Monitor settings: 115200 baud, line ending "Newline" (or "No line ending").
  Type one character and press Enter:
    +   duty up by 16 counts (about 3 %)
    -   duty down by 16 counts
    >   duty up by 4 counts (about 0.8 %)   - fine steps for Stage 6
    <   duty down by 4 counts
    0   duty to zero
    e   enable the IR2104 driver   (D8 goes HIGH) - needed before the MOSFET can switch
    d   disable the driver (D8 LOW) and set duty to zero
    z   re-zero the current sensor (do this with NO current flowing)
    s   print one reading right now

  Safety (only while the driver is ON): if the panel-side current is above
  I_TRIP, the estimated inductor current is above IL_TRIP, or the battery
  reading is above 15.0 V, the duty is pulled down by 16 counts automatically.

  Pins:  A0 = panel divider, A1 = battery divider, A2 = ACS712 OUT,
         D9 = PWM to IR2104 IN, D8 = IR2104 SD (active-low), A4/A5 = LCD (I2C)
*/

#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ======================= YOU MAY NEED TO CHANGE THESE =======================
const uint8_t LCD_ADDR = 0x27;      // 0x27 or 0x3F - find yours with the Stage 1 scanner
float VREF   = 5.00;                // measure the Uno 5V pin with a multimeter and type it here
float VP_CAL = 1.000;               // panel divider fix   = multimeter / sketch
float VB_CAL = 1.000;               // battery divider fix = multimeter / sketch
float I_CAL  = 1.000;               // current fix         = multimeter / sketch
// ============================================================================

const uint8_t PIN_PWM = 9;          // OC1A -> IR2104 IN
const uint8_t PIN_SD  = 8;          // IR2104 SD: HIGH = driver ON, LOW = OFF
const uint8_t PIN_VP  = A0;
const uint8_t PIN_VB  = A1;
const uint8_t PIN_IP  = A2;
const float DIV_RATIO = (100.0 + 22.0) / 22.0;   // 5.545
const float ACS_SENS  = 0.185;                   // ACS712-05B: 0.185 V per amp at a 5.00 V supply (scales with VREF)
const int   PWM_TOP   = 511;                     // 16 MHz / 512 = 31.25 kHz
const int   DUTY_CAP  = 480;                     // never more than about 94 %
const float I_TRIP    = 0.80;                    // A, panel side
const float IL_TRIP   = 0.80;                    // A, estimated inductor (output) current
const float V_TRIP    = 15.0;                    // V, battery

LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
int   duty = 0;
bool  driverOn = false;
float acsOffset = 2.5;
float vp = 0, vb = 0, vi = 0, ip = 0;
unsigned long tPrint = 0, tSafe = 0;

void setDuty(int d) {
  duty = constrain(d, 0, DUTY_CAP);
  if (duty == 0) {                        // fast PWM would still give a tiny pulse: disconnect the pin
    TCCR1A &= ~_BV(COM1A1);
    digitalWrite(PIN_PWM, LOW);
  } else {
    TCCR1A |= _BV(COM1A1);
    OCR1A = duty;                         // pin is HIGH for (OCR1A + 1) of 512 timer steps
  }
}

float dutyPercent() { return duty == 0 ? 0.0 : (duty + 1) * 100.0 / (PWM_TOP + 1); }

float readAvg(uint8_t pin, uint8_t n = 64) {
  analogRead(pin);                        // first reading after switching channel is thrown away
  uint32_t s = 0;
  for (uint8_t i = 0; i < n; i++) s += analogRead(pin);
  return (float)s / n;
}

float toVolts(float counts) { return counts * VREF / 1023.0; }

void zeroCurrent() {
  acsOffset = toVolts(readAvg(PIN_IP, 255));
  Serial.print(F("ACS712 zero-current voltage = "));
  Serial.print(acsOffset, 3);
  Serial.print(F(" V   (should be about half of VREF = "));
  Serial.print(VREF / 2.0, 2);
  Serial.println(F(" V)"));
}

void measure() {
  vp = toVolts(readAvg(PIN_VP)) * DIV_RATIO * VP_CAL;
  vb = toVolts(readAvg(PIN_VB)) * DIV_RATIO * VB_CAL;
  vi = toVolts(readAvg(PIN_IP));
  ip = (vi - acsOffset) / (ACS_SENS * VREF / 5.0) * I_CAL;
}

float inductorEstimate() { return (vb > 5.0 && ip > 0) ? vp * ip * 0.9 / vb : 0.0; }

void safety() {
  if (!driverOn || duty == 0) return;
  if (ip > I_TRIP || inductorEstimate() > IL_TRIP || vb > V_TRIP) {
    setDuty(duty - 16);
    Serial.println(F("!! limit reached - duty reduced automatically"));
  }
}

void printReading() {
  Serial.print(F("Vpanel=")); Serial.print(vp, 2);
  Serial.print(F(" V  Vbat="));  Serial.print(vb, 2);
  Serial.print(F(" V  I=")); Serial.print(ip, 3);
  Serial.print(F(" A  P=")); Serial.print(vp * (ip > 0 ? ip : 0), 2);
  Serial.print(F(" W  ACSpin=")); Serial.print(vi, 3);
  Serial.print(F(" V  duty=")); Serial.print(duty);
  Serial.print(F(" (")); Serial.print(dutyPercent(), 1);
  Serial.print(F(" %)  D9 average should be ")); Serial.print(5.0 * dutyPercent() / 100.0, 2);
  Serial.print(F(" V  driver="));
  Serial.println(driverOn ? F("ON") : F("OFF"));

  char a[10], b[10], t[32];
  dtostrf(vp, 4, 1, a); dtostrf(ip, 4, 2, b);
  snprintf(t, sizeof t, "P%sV I%sA", a, b);
  lcd.setCursor(0, 0); lcd.print(t); lcd.print("   ");
  dtostrf(vb, 4, 1, a);
  snprintf(t, sizeof t, "B%sV D%3d%s", a, (int)(dutyPercent() + 0.5), driverOn ? " ON" : "OFF");
  lcd.setCursor(0, 1); lcd.print(t); lcd.print("  ");
}

void setup() {
  pinMode(PIN_SD, OUTPUT);
  digitalWrite(PIN_SD, LOW);            // driver OFF (IR2104 SD is active-low)
  pinMode(PIN_PWM, OUTPUT);
  digitalWrite(PIN_PWM, LOW);
  TCCR1A = _BV(WGM11);                  // fast PWM mode 14, TOP = ICR1, pin 9 disconnected until duty > 0
  TCCR1B = _BV(WGM13) | _BV(WGM12) | _BV(CS10);
  ICR1 = PWM_TOP;                       // 16 MHz / 512 = 31.25 kHz
  OCR1A = 0;

  Serial.begin(115200);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0); lcd.print("Bench test OK");
  zeroCurrent();
  Serial.println(F("Commands: + - > < 0 e d z s"));
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '+') setDuty(duty + 16);
    else if (c == '-') setDuty(duty - 16);
    else if (c == '>') setDuty(duty + 4);
    else if (c == '<') setDuty(duty - 4);
    else if (c == '0') setDuty(0);
    else if (c == 'e') { digitalWrite(PIN_SD, HIGH); driverOn = true; }
    else if (c == 'd') { setDuty(0); digitalWrite(PIN_SD, LOW); driverOn = false; }
    else if (c == 'z') zeroCurrent();
    else if (c == 's') { measure(); }
    else continue;
    measure();
    printReading();
  }
  if (millis() - tSafe > 200) {          // safety check 5 times per second
    tSafe = millis();
    measure();
    safety();
  }
  if (millis() - tPrint > 1000) {
    tPrint = millis();
    printReading();
  }
}
