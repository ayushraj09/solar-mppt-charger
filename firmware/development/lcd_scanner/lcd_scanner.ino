/*
  Stage 1 - find the LCD address and show a message (Arduino Uno)
  Library needed: "LiquidCrystal I2C" by Frank de Brabander
  Open Serial Monitor at 9600 baud.
*/
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

uint8_t lcdAddress = 0;

void setup() {
  Serial.begin(9600);
  Wire.begin();
  Serial.println(F("Scanning I2C bus..."));
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      Serial.print(F("I2C device found at 0x"));
      Serial.println(a, HEX);
      lcdAddress = a;                   // the LCD backpack is normally the only device
    }
  }
  if (lcdAddress == 0) {
    Serial.println(F("Nothing found - check SDA(A4), SCL(A5), 5V and GND wires."));
    return;
  }
  LiquidCrystal_I2C lcd(lcdAddress, 16, 2);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0); lcd.print("MPPT CHARGER");
  lcd.setCursor(0, 1); lcd.print("Stage 1 OK");
  Serial.println(F("Message sent to the LCD. If the screen is blank, turn the blue contrast screw."));
}

void loop() {}
