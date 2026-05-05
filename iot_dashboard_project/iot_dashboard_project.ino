#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <DHT.h>
#include <ESP32Servo.h>

#include "addons/TokenHelper.h"
#include "addons/RTDBHelper.h"

// ── WiFi Credentials ──────────────────────────────────────
const char* ssid     = "";
const char* password = "";

// ── Firebase ──────────────────────────────────────────────
#define API_KEY      "AIzaSyBbUPhBLfj0CdSY29uSDAws7PsXJDiyJXU"
#define DATABASE_URL "https://g4-iot-dashboard-default-rtdb.firebaseio.com"

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// ── Pin Definitions ───────────────────────────────────────
#define DHT_PIN    4
#define TRIG_PIN   5
#define ECHO_PIN   18
#define SERVO_PIN  14
#define LED1_PIN   26
#define LED2_PIN   27

// ── Constants ─────────────────────────────────────────────
#define DISTANCE_THRESHOLD 20
#define DHT_TYPE           DHT11
#define SEND_INTERVAL      3000
#define CONTROL_INTERVAL   500

// ── Hardware Objects ──────────────────────────────────────
DHT   dht(DHT_PIN, DHT_TYPE);
Servo gateServo;

// ── Timing ────────────────────────────────────────────────
unsigned long lastSendTime    = 0;
unsigned long lastControlTime = 0;

// ── State ─────────────────────────────────────────────────
bool signupOK        = false;
bool autoGateMode    = true;
int  servoAngle      = 0;
bool led1State       = false;
int  led2Brightness  = 0;

// ─────────────────────────────────────────────────────────
// ULTRASONIC
// ─────────────────────────────────────────────────────────
float readDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duration == 0) return 999;
  return duration * 0.034 / 2;
}

// ─────────────────────────────────────────────────────────
// GATE CONTROL
// ─────────────────────────────────────────────────────────
void openGate() {
  if (servoAngle != 90) {
    servoAngle = 90;
    gateServo.write(90);
    Serial.println("Gate OPENED");
  }
}

void closeGate() {
  if (servoAngle != 0) {
    servoAngle = 0;
    gateServo.write(0);
    Serial.println("Gate CLOSED");
  }
}

// ─────────────────────────────────────────────────────────
// SEND SENSOR DATA TO FIREBASE
// ─────────────────────────────────────────────────────────
void sendSensorData(float temp, float hum, float dist) {
  if (Firebase.RTDB.setFloat(&fbdo, "/sensors/temperature", temp)) {
    Serial.println("Temperature sent OK");
  } else {
    Serial.println("Temp FAILED: " + fbdo.errorReason());
  }

  if (Firebase.RTDB.setFloat(&fbdo, "/sensors/humidity", hum)) {
    Serial.println("Humidity sent OK");
  } else {
    Serial.println("Humidity FAILED: " + fbdo.errorReason());
  }

  if (Firebase.RTDB.setFloat(&fbdo, "/sensors/distance", dist)) {
    Serial.println("Distance sent OK");
  } else {
    Serial.println("Distance FAILED: " + fbdo.errorReason());
  }

  if (Firebase.RTDB.setInt(&fbdo, "/sensors/servoAngle", servoAngle)) {
    Serial.println("ServoAngle sent OK");
  } else {
    Serial.println("ServoAngle FAILED: " + fbdo.errorReason());
  }

  Serial.printf("Sent → Temp:%.1f  Hum:%.1f  Dist:%.1f\n", temp, hum, dist);
}

// ─────────────────────────────────────────────────────────
// READ CONTROL COMMANDS FROM FIREBASE
// ─────────────────────────────────────────────────────────
void readControls() {

  // ── LED 1 ─────────────────────────────────────────────
  if (Firebase.RTDB.getBool(&fbdo, "/controls/led1")) {
    bool newLed1 = fbdo.boolData();
    if (newLed1 != led1State) {
      led1State = newLed1;
      digitalWrite(LED1_PIN, led1State ? HIGH : LOW);
      Serial.println("LED1: " + String(led1State ? "ON" : "OFF"));
    }
  }

  // ── LED 2 brightness ──────────────────────────────────
  if (Firebase.RTDB.getInt(&fbdo, "/controls/led2")) {
    int newBrightness = fbdo.intData();
    if (newBrightness != led2Brightness) {
      led2Brightness = newBrightness;
      ledcWrite(LED2_PIN, led2Brightness);
      Serial.println("LED2 brightness: " + String(led2Brightness));
    }
  }

  // ── Auto gate mode ────────────────────────────────────
  if (Firebase.RTDB.getBool(&fbdo, "/controls/autoGate")) {
    autoGateMode = fbdo.boolData();
  }

  // ── Manual servo control ──────────────────────────────
  if (!autoGateMode) {
    if (Firebase.RTDB.getInt(&fbdo, "/controls/servo")) {
      int newAngle = fbdo.intData();
      if (newAngle != servoAngle) {
        servoAngle = newAngle;
        gateServo.write(servoAngle);
        Serial.println("Servo manual: " + String(servoAngle));
      }
    }
  }
}

// ─────────────────────────────────────────────────────────
// SETUP
// ─────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  // ── Pin setup ─────────────────────────────────────────
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(LED1_PIN, OUTPUT);

  // Servo
  gateServo.attach(SERVO_PIN, 500, 2400);
  gateServo.write(0);

  // PWM for LED2
  ledcAttach(LED2_PIN, 5000, 8);

  // DHT
  dht.begin();

  // ── WiFi ──────────────────────────────────────────────
  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected! IP: " + WiFi.localIP().toString());

  // ── Firebase ──────────────────────────────────────────
  config.api_key      = API_KEY;
  config.database_url = DATABASE_URL;

  if (Firebase.signUp(&config, &auth, "", "")) {
    Serial.println("Firebase signup OK");
    signupOK = true;
  } else {
    Serial.printf("Signup failed: %s\n",
      config.signer.signupError.message.c_str());
    signupOK = true; // Still try with open rules
  }

  config.token_status_callback = tokenStatusCallback;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  // Initialize control values in Firebase
  Firebase.RTDB.setBool(&fbdo, "/controls/led1",     false);
  Firebase.RTDB.setInt( &fbdo, "/controls/led2",     0);
  Firebase.RTDB.setInt( &fbdo, "/controls/servo",    0);
  Firebase.RTDB.setBool(&fbdo, "/controls/autoGate", true);

  Serial.println("System ready.");
}

// ─────────────────────────────────────────────────────────
// LOOP
// ─────────────────────────────────────────────────────────
void loop() {
  unsigned long now = millis();

  // ── Send sensor data every 3 seconds ──────────────────
  if (Firebase.ready() && signupOK &&
      now - lastSendTime >= SEND_INTERVAL) {
    lastSendTime = now;

    float temp = dht.readTemperature();
    float hum  = dht.readHumidity();
    float dist = readDistance();

    if (!isnan(temp) && !isnan(hum)) {
      sendSensorData(temp, hum, dist);

      // Gate decision
      Serial.println("--- Gate Decision ---");
      Serial.print("autoGateMode: "); Serial.println(autoGateMode ? "true" : "false");
      Serial.print("Distance: ");     Serial.println(dist);
      Serial.print("Threshold: ");    Serial.println(DISTANCE_THRESHOLD);
      Serial.print("Servo angle: ");  Serial.println(servoAngle);

      if (autoGateMode) {
        if (dist < DISTANCE_THRESHOLD) {
          Serial.println("Action: OPEN");
          openGate();
        } else {
          Serial.println("Action: CLOSE");
          closeGate();
        }
      } else {
        Serial.println("Action: MANUAL MODE");
      }
      Serial.println("--------------------");

    } else {
      Serial.println("DHT read failed");
    }
  }

  // ── Read controls every 500ms ─────────────────────────
  if (Firebase.ready() && signupOK &&
      now - lastControlTime >= CONTROL_INTERVAL) {
    lastControlTime = now;
    readControls();
  }
}