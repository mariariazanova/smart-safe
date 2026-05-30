#include <Adafruit_Fingerprint.h>
#include <Keypad.h>
#include <EEPROM.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Servo.h>
#include <hcsr04.h>

// ================= LCD =================
LiquidCrystal_I2C lcd(0x27,20,4);  // set the LCD address to 0x27 for a 16 chars and 2 line display

// ================= FINGERPRINT =================
SoftwareSerial mySerial(2, 3);
Adafruit_Fingerprint finger = Adafruit_Fingerprint(&mySerial);

bool fingerReleased = true;       // if user has taken off finger from sensor

const unsigned long START_FINISH = 5000;    // time after START state starts (to go to  FINGER_PRINT_ENTRY state)

// ================= KEYPAD =================
const byte ROWS = 4;
const byte COLS = 4;

char keys[ROWS][COLS] = {
  {'1','2','3','A'},
  {'4','5','6','B'},
  {'7','8','9','C'},
  {'*','0','#','D'}
};

byte rowPins[ROWS] = {4, 5, 8, 9};
byte colPins[COLS] = {10, 11, A0, A1};

Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

String inputPIN = "";

// ================= SERVO =================
Servo lockServo;
int servoPin = 12;

unsigned long servoStartTime = 0;
bool servoMoving = false;

const unsigned long CLOSING_FINISH = 3000;    // time after lock is closed by servo to go to FINGER_PRINT_ENTRY state)
const unsigned long DETACH_TIME = 300;    // time after which servo motor is electronically detached to prevent jitter and micro-movements

// ================= DISTANCE SENSOR =================
#define TRIG_PIN A2
#define ECHO_PIN A3

HCSR04 hcsr04(TRIG_PIN, ECHO_PIN, 20, 4000);

float DISTANCE_THRESHOLD = 6.0;  // distance to track safe door is close enough to lock safe

// ================= LEDs =================
#define GREEN_LED 6
#define RED_LED 7

// ================= LOCKED STATE =================
int wrongAttempts = 0;
const int MAX_ATTEMPTS = 3;
unsigned long lockStartTime = 0;
const unsigned long LOCK_DURATION = 10000;  // duration of locked state

// ================= SAFE =================
unsigned long accessTime = 0;               // time from the moment lock is opened
const unsigned long OPEN_TIMEOUT = 5000;    // time after lock is opened to close door automatically
bool lockIsOpen = false;

// ================= MACHINE STATE =================
enum State {
  START,
  FINGER_PRINT_ENTRY,
  PIN_ENTRY,
  ACCESS_GRANTED,
  CLOSING,
  LOCKED
};

State state = START;

unsigned long startTime = 0;                // time from the moment loop starts

void setup() {
  Serial.begin(9600);

  pinMode(GREEN_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);

   setLED(false, false);
      
  finger.begin(57600);            // set the data rate for the fingerprint sensor serial port

  // start screen
  lcd.init();                      // initialize lcd 
  lcd.init();
  lcd.backlight();

  lcd.setCursor(3,0);
  lcd.print("SMART SAFE");

  closeLock();

  // start timer
  startTime = millis();
}

void loop() {
  updateServo();

  switch (state) {
    case START:
      if (millis() - startTime >= START_FINISH) {
        state = FINGER_PRINT_ENTRY;
        showScreen("Scan your finger");
      }

      break;
    case FINGER_PRINT_ENTRY:
      getFingerprintID();

      break;
    case PIN_ENTRY:
      handleKeypad();

      break;
    case ACCESS_GRANTED:
      if (!lockIsOpen) {
        openLock();
        setLED(false, true);
        accessTime = millis();
      }

      if (millis() - accessTime >= OPEN_TIMEOUT) {
        if (doorIsClosed()) {
          closeLock();
          setLED(false, false);

          accessTime = millis();
          state = CLOSING;
        }
      }

      break;
    case CLOSING:
      if (millis() - accessTime >= CLOSING_FINISH) {
        Serial.println("Lock is closed. Return to scanner.");
        wrongAttempts = 0;              // Reset wrong attempts number
        state = FINGER_PRINT_ENTRY;
        showScreen("Scan your finger");
      }

      break;  
    case LOCKED:
      setLED(true, false);
      
      if (millis() - lockStartTime >= LOCK_DURATION) {
        wrongAttempts = 0;              // Reset wrong attempts number
        setLED(false, false);
        state = FINGER_PRINT_ENTRY;
        showScreen("Scan your finger");
      }
      break;
  }
}

// ================= FINGERPRINT =================
uint8_t getFingerprintID() {
  uint8_t p = finger.getImage();
  
  switch (p) {
    case FINGERPRINT_OK:
      Serial.println("Image taken");
      break;
    case FINGERPRINT_NOFINGER:
      Serial.println("No finger detected");
      if (!fingerReleased) {
        Serial.println("Finger removed from sensor");
        fingerReleased = true;
        showScreen("Scan your finger");
        setLED(false, false);
      }
      return p;
    case FINGERPRINT_PACKETRECIEVEERR:
      Serial.println("Communication error");
      return p;
    case FINGERPRINT_IMAGEFAIL:
      Serial.println("Imaging error");
      return p;
    default:
      Serial.println("Unknown error");
      return p;
  }

  // OK success!

  if (fingerReleased) {
    p = finger.image2Tz();

    switch (p) {
      case FINGERPRINT_OK:
        Serial.println("Image converted");
        break;
      case FINGERPRINT_IMAGEMESS:
        Serial.println("Image too messy");
        return p;
      case FINGERPRINT_PACKETRECIEVEERR:
        Serial.println("Communication error");
        return p;
      case FINGERPRINT_FEATUREFAIL:
        Serial.println("Could not find fingerprint features");
        return p;
      case FINGERPRINT_INVALIDIMAGE:
        Serial.println("Could not find fingerprint features");
        return p;
      default:
        Serial.println("Unknown error");
        return p;
    }

    // OK converted!
    p = finger.fingerSearch();

    if (p == FINGERPRINT_OK) {
      Serial.println("Found a print match!");
    } else if (p == FINGERPRINT_PACKETRECIEVEERR) {
      Serial.println("Communication error");
      return p;
    } else if (p == FINGERPRINT_NOTFOUND) {
      Serial.println("Did not find a match");
      fingerReleased = false;
      setLED(true, false);
      digitalWrite(RED_LED, HIGH);
      showScreen("WRONG ATTEMPT!");
      wrongAttempts++;
      Serial.print("Wrong attempts number: ");
      Serial.println(wrongAttempts);

      lockSystem();
      return p;
    } else {
      Serial.println("Unknown error");
      return p;
    }

    // found a match!
    Serial.print("Found ID #");
    Serial.print(finger.fingerID);
    Serial.print(" with confidence of ");
    Serial.println(finger.confidence);

    state = PIN_ENTRY;
    setLED(false, false);
    
    showScreen("Enter PIN");

    return finger.fingerID;
  }
}

 // ================= KEYPAD =================
 void handleKeypad() {
  char key = keypad.getKey();

  if (!key) return;

  if (key) {
    if (key == '#') {
      checkPIN();
    }
    else if (key == '*') {
      inputPIN = "";
    }
    else {
      inputPIN += key;
      Serial.println(inputPIN);
    }
  }
}

void checkPIN() {

  String storedPIN = getStoredPIN();

  if (inputPIN == storedPIN) {
    Serial.println("PIN is OK");

    state = ACCESS_GRANTED;
    
    showScreen("SAFE IS OPENED");
  } else {
    Serial.println("PIN is wrong");
    setLED(true, false);
    showScreen("WRONG ATTEMPT!");
    wrongAttempts++;
    Serial.print("Wrong attempts number: ");
    Serial.println(wrongAttempts);

    lockSystem();
  }

  inputPIN = "";
}

String getStoredPIN() {
  String pin = "";
  for (int i = 0; i < 4; i++) {
    pin += char(EEPROM.read(i) + '0');
  }
  return pin;
}

// ================= SERVO =================
void openLock() {
  showScreen("SAFE IS OPENED");

  lockServo.attach(servoPin);
  lockServo.write(180);
  // delay(3000);

  servoStartTime = millis();
  servoMoving = true;
  lockIsOpen = true;
}

void closeLock() {
  showScreen("SAFE IS CLOSED");

  lockServo.attach(servoPin);
  lockServo.write(90);

  servoStartTime = millis();
  servoMoving = true;
  lockIsOpen = false;
}

// detach servo to avoid micro-movements
void updateServo() {
  if (servoMoving && millis() - servoStartTime > DETACH_TIME) {
    lockServo.detach();
    servoMoving = false;
  }
}

// =============== LED =================
void setLED(bool red, bool green) {
  digitalWrite(RED_LED, red);
  digitalWrite(GREEN_LED, green);
}

// ================= SAFE =================
bool doorIsClosed() {
    float sum = 0;

    for (int i = 0; i < 3; i++) {
      sum += hcsr04.distanceInMillimeters() / 10.0;
    }

    float avgDistance = sum / 3;

    Serial.print("Safe door distance: ");
    Serial.print(avgDistance);

    return avgDistance < DISTANCE_THRESHOLD;
}

// ================= SCREEN =================
void showScreen(const char* line1) {
  lcd.clear();
  lcd.setCursor(0,0);
  lcd.print(line1);
}

void lockSystem() {
  if (wrongAttempts >= MAX_ATTEMPTS) {
      state = LOCKED;
      lockStartTime = millis();
      showScreen("SYSTEM IS LOCKED");
    }
}
