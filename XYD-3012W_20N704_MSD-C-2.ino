#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <stdio.h>

// 1. Инверсия ШИМ (false — обычно, true — наоборот)
const bool INVERT_PWM = false;

// 2. Количество импульсов за 1 оборот:
const unsigned long PULSES_PER_REV = 20;

// 3. Фильтр помех (в микросекундах)
const unsigned long NOISE_FILTER_MICROS = 150;

// Укажите адрес вашего дисплея (обычно 0x3F или 0x27)
LiquidCrystal_I2C lcd(0x3F, 16, 2);

// Пины мотора и потенциометра
const int pwmPin = 9; // Timer 1 (OC1A) - 25 кГц
const int tachPin = 2;
const int potPin = A0;

// Пины кнопок
const int btnDirPin = 3;
const int btnStopPin = 4;
const int btnPowerPin = 8; // Кнопка переключения светодиода (фиксация)

// Пины светодиодов
const int ledFwdPin = 5;
const int ledRevPin = 6;
const int ledStopPin = 7;
const int ledPowerPin = 10; // Светодиод на пине D10

volatile unsigned long pulseCount = 0;
volatile unsigned long lastPulseMicros = 0;
unsigned long lastRpmTime = 0;
unsigned long lastLcdUpdateTime = 0;

// Переменные для сглаживания потенциометра
int lastPotValue = -100;
int currentPwmPercent = -1;
unsigned long currentRpm = 0;

// Переменные для антидребезга кнопки FWD/REV
bool isForward = true;
bool dirBtnState = HIGH;
bool lastDirBtnReading = HIGH;
unsigned long lastDirDebounceTime = 0;

// Переменные для антидребезга кнопки на пине D8
// false — при старте светодиод не горит; нажатие на кнопку включит его
bool isPowerLedOn = false; 
bool powerBtnState = HIGH;
bool lastPowerBtnReading = HIGH;
unsigned long lastPowerDebounceTime = 0;

const unsigned long debounceDelay = 50;

// Флаг необходимости обновить экран
bool needLcdRedraw = true;
bool lastStopState = false;

void countPulse() {
  unsigned long nowMicros = micros();
  if (nowMicros - lastPulseMicros >= NOISE_FILTER_MICROS) {
    pulseCount++;
    lastPulseMicros = nowMicros;
  }
}

// Настройка Timer 1 на частоту 25 кГц для пина D9
void setupPWM25kHz() {
  pinMode(pwmPin, OUTPUT);
  TCCR1A = 0;
  TCCR1B = 0;
  TCNT1  = 0;

  TCCR1A = _BV(COM1A1) | _BV(WGM11);
  TCCR1B = _BV(WGM13) | _BV(CS10);
  ICR1   = 320;
  OCR1A  = 0;
}

void setPWM25kHz(uint16_t duty) {
  if (duty > 320) duty = 320;
  OCR1A = duty;
}

void updateDirectionLeds() {
  digitalWrite(ledFwdPin, isForward ? HIGH : LOW);
  digitalWrite(ledRevPin, isForward ? LOW : HIGH);
}

// Безопасная отрисовка обеих строк дисплея целиком (ровно по 16 символов)
void redrawLcd(bool isStopPressed) {
  char line0[17];
  char line1[17];

  // Формируем 1-ю строку: "PWM:100% DIR:FWD" (ровно 16 символов)
  snprintf(line0, sizeof(line0), "PWM:%-4d DIR:%s", currentPwmPercent, isForward ? "FWD" : "REV");
  
  // Вставляем знак '%' сразу после числа процентов
  if (currentPwmPercent < 10) {
    line0[5] = '%';
  } else if (currentPwmPercent < 100) {
    line0[6] = '%';
  } else {
    line0[7] = '%';
  }

  // Формируем 2-ю строку: "RPM:12345   STOP" (ровно 16 символов)
  snprintf(line1, sizeof(line1), "RPM:%-8lu%s", currentRpm, isStopPressed ? "STOP" : "    ");

  lcd.setCursor(0, 0);
  lcd.print(line0);
  lcd.setCursor(0, 1);
  lcd.print(line1);
}

void setup() {
  lcd.init();
  lcd.backlight();

  setupPWM25kHz();

  pinMode(tachPin, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(tachPin), countPulse, FALLING);

  pinMode(btnDirPin, INPUT_PULLUP);
  pinMode(btnStopPin, INPUT_PULLUP);
  pinMode(btnPowerPin, INPUT_PULLUP);

  pinMode(ledFwdPin, OUTPUT);
  pinMode(ledRevPin, OUTPUT);
  pinMode(ledStopPin, OUTPUT);
  pinMode(ledPowerPin, OUTPUT);

  // При старте светодиод на D10 выключен (LOW)
  digitalWrite(ledPowerPin, isPowerLedOn ? HIGH : LOW);
  updateDirectionLeds();

  lastRpmTime = millis();
  redrawLcd(false);
}

void loop() {
  unsigned long now = millis();

  // 0. Антидребезг кнопки включения светодиода (D8 -> D10)
  bool powerReading = digitalRead(btnPowerPin);
  if (powerReading != lastPowerBtnReading) {
    lastPowerDebounceTime = now;
  }
  if ((now - lastPowerDebounceTime) > debounceDelay) {
    if (powerReading != powerBtnState) {
      powerBtnState = powerReading;
      if (powerBtnState == LOW) {
        isPowerLedOn = !isPowerLedOn;
        digitalWrite(ledPowerPin, isPowerLedOn ? HIGH : LOW);
      }
    }
  }
  lastPowerBtnReading = powerReading;

  // 1. Антидребезг кнопки FWD / REV
  bool reading = digitalRead(btnDirPin);
  if (reading != lastDirBtnReading) {
    lastDirDebounceTime = now;
  }
  if ((now - lastDirDebounceTime) > debounceDelay) {
    if (reading != dirBtnState) {
      dirBtnState = reading;
      if (dirBtnState == LOW) {
        isForward = !isForward;
        updateDirectionLeds();
        needLcdRedraw = true;
      }
    }
  }
  lastDirBtnReading = reading;

  // 2. Обработка кнопки удержания STOP
  bool isStopPressed = (digitalRead(btnStopPin) == LOW);
  if (isStopPressed != lastStopState) {
    digitalWrite(ledStopPin, isStopPressed ? HIGH : LOW);
    lastStopState = isStopPressed;
    needLcdRedraw = true;
  }

  // 3. Регулировка ШИМ с фильтрацией дребезга потенциометра
  int potValue = analogRead(potPin);
  if (abs(potValue - lastPotValue) >= 4 || potValue == 0 || potValue == 1023) {
    lastPotValue = potValue;
  }

  int pwmDuty = map(lastPotValue, 0, 1023, 0, 320);
  if (isStopPressed) {
    pwmDuty = 0;
  }

  if (INVERT_PWM) {
    setPWM25kHz(320 - pwmDuty);
  } else {
    setPWM25kHz(pwmDuty);
  }

  int newPwmPercent = map(pwmDuty, 0, 320, 0, 100);
  if (newPwmPercent != currentPwmPercent) {
    currentPwmPercent = newPwmPercent;
    needLcdRedraw = true;
  }

  // 4. Подсчёт оборотов раз в секунду
  unsigned long dt = now - lastRpmTime;
  if (dt >= 1000) {
    noInterrupts();
    unsigned long pulses = pulseCount;
    pulseCount = 0;
    interrupts();

    currentRpm = (pulses * (60000UL / PULSES_PER_REV)) / dt;
    lastRpmTime = now;
    needLcdRedraw = true;
  }

  // 5. Обновление дисплея не чаще 10 раз в секунду
  if (needLcdRedraw && (now - lastLcdUpdateTime >= 100)) {
    redrawLcd(isStopPressed);
    lastLcdUpdateTime = now;
    needLcdRedraw = false;
  }
}
