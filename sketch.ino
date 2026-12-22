#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <ESP32Servo.h>
#include <Keypad.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ===================== KONFIGURASI WIFI & MQTT =====================
const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASS = "";
const char* MQTT_HOST = "broker.hivemq.com";
const uint16_t MQTT_PORT = 1883;

const char* TOPIC_STATUS      = "smartdoor/zennz11/pintu/status";
const char* TOPIC_LOG         = "smartdoor/zennz11/pintu/log";
const char* TOPIC_CMD_LOCK    = "smartdoor/zennz11/pintu/cmd/lock";
const char* TOPIC_CMD_ARMED   = "smartdoor/zennz11/pintu/cmd/armed";
const char* TOPIC_CMD_VERIFY  = "smartdoor/zennz11/pintu/cmd/verify";
const char* TOPIC_CMD_PIN     = "smartdoor/zennz11/pintu/cmd/pin";
const char* TOPIC_CMD_RESET   = "smartdoor/zennz11/pintu/cmd/alarm_reset";

// ===================== PIN DEFINITIONS =====================
const int SERVO_PIN  = 18;
const int PIR_PIN    = 19;
const int BUZZER_PIN = 23;
const int I2C_SDA    = 21;
const int I2C_SCL    = 22;

const byte KEYPAD_ROWS = 4;
const byte KEYPAD_COLS = 4;
char KEYS[KEYPAD_ROWS][KEYPAD_COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};
byte ROW_PINS[KEYPAD_ROWS] = {13, 14, 27, 26};
byte COL_PINS[KEYPAD_COLS] = {25, 33, 32, 4};

// ===================== OBJEK PERANGKAT =====================
WiFiClient espClient;
PubSubClient mqtt(espClient);
Servo lockServo;
LiquidCrystal_I2C lcd(0x27, 16, 2);
Keypad keypad = Keypad(makeKeymap(KEYS), ROW_PINS, COL_PINS, KEYPAD_ROWS, KEYPAD_COLS);

// ===================== CONSTANTS & STATE =====================
const int SERVO_LOCKED_ANGLE   = 0;
const int SERVO_UNLOCKED_ANGLE = 90;
const int BUZZER_LEDC_CHANNEL  = 4; // Timer 2 terpisah dari Timer 0 milik ESP32Servo

String currentPin     = "1234";
String enteredPin     = "";
bool isLocked         = true;
bool isArmed          = false;
bool alarmActive      = false;
bool lastPirState     = false;
int failedAttempts    = 0;
String lastEventText  = "Sistem siap";

// Timer non-blocking
unsigned long lastWifiAttempt   = 0;
unsigned long lastMqttAttempt   = 0;
unsigned long lastStatusPublish = 0;
unsigned long lcdNoticeUntil    = 0;
String lcdNoticeLine1           = "";
String lcdNoticeLine2           = "";
String lastLcdRow0              = "";
String lastLcdRow1              = "";

// State machine Buzzer non-blocking
unsigned long beepEndAt         = 0;
int pendingErrorBeeps           = 0;
unsigned long nextErrorStepAt   = 0;
bool errorBeepOn                = false;
unsigned long lastSirenToggle   = 0;
bool sirenHighTone              = false;

// ===================== HELPER BUZZER (KOMPATIBEL ESP32 CORE v2 & v3) =====================
void buzzerInit(int pin) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttachChannel(pin, 2000, 8, BUZZER_LEDC_CHANNEL);
#else
  ledcSetup(BUZZER_LEDC_CHANNEL, 2000, 8);
  ledcAttachPin(pin, BUZZER_LEDC_CHANNEL);
#endif
}

void buzzerTone(int pin, uint32_t freq) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWriteTone(pin, freq);
#else
  ledcWriteTone(BUZZER_LEDC_CHANNEL, freq);
#endif
}

void triggerShortBeep(uint32_t freq, unsigned long durationMs) {
  if (alarmActive) return;
  buzzerTone(BUZZER_PIN, freq);
  beepEndAt = millis() + durationMs;
}

void triggerErrorBeeps(int count) {
  if (alarmActive) return;
  pendingErrorBeeps = count;
  errorBeepOn = false;
  nextErrorStepAt = millis();
}

void updateBuzzer() {
  unsigned long now = millis();

  if (alarmActive) {
    if (now - lastSirenToggle >= 250) {
      lastSirenToggle = now;
      sirenHighTone = !sirenHighTone;
      buzzerTone(BUZZER_PIN, sirenHighTone ? 1900 : 1100);
    }
    return;
  }

  if (pendingErrorBeeps > 0) {
    if (now >= nextErrorStepAt) {
      if (!errorBeepOn) {
        buzzerTone(BUZZER_PIN, 600);
        errorBeepOn = true;
        nextErrorStepAt = now + 120;
      } else {
        buzzerTone(BUZZER_PIN, 0);
        errorBeepOn = false;
        pendingErrorBeeps--;
        nextErrorStepAt = now + 100;
      }
    }
    return;
  }

  if (beepEndAt > 0 && now >= beepEndAt) {
    buzzerTone(BUZZER_PIN, 0);
    beepEndAt = 0;
  }
}

// ===================== HELPER LCD NON-BLOCKING =====================
String pad16(const String& text) {
  if (text.length() >= 16) return text.substring(0, 16);
  String out = text;
  while (out.length() < 16) out += ' ';
  return out;
}

void showLcdNotice(const String& line1, const String& line2, unsigned long durationMs = 2500) {
  lcdNoticeLine1 = line1;
  lcdNoticeLine2 = line2;
  lcdNoticeUntil = millis() + durationMs;
}

void updateLcd() {
  String row0, row1;
  unsigned long now = millis();

  if (now < lcdNoticeUntil) {
    row0 = pad16(lcdNoticeLine1);
    row1 = pad16(lcdNoticeLine2);
  } else if (alarmActive) {
    row0 = pad16("!! ALARM AKTIF !!");
    row1 = pad16("GERAKAN / BAHAYA");
  } else {
    String lockStr = isLocked ? "LOCK  " : "UNLOCK";
    String armStr  = isArmed ? "ARMED" : "SAFE ";
    String netStr  = mqtt.connected() ? "M" : "!";
    row0 = pad16(lockStr + " " + armStr + " [" + netStr + "]");

    if (enteredPin.length() > 0) {
      String stars = "";
      for (size_t i = 0; i < enteredPin.length(); i++) stars += '*';
      row1 = pad16("PIN: " + stars);
    } else {
      row1 = pad16("PIN+# | *=Kunci");
    }
  }

  if (row0 != lastLcdRow0) {
    lcd.setCursor(0, 0);
    lcd.print(row0);
    lastLcdRow0 = row0;
  }
  if (row1 != lastLcdRow1) {
    lcd.setCursor(0, 1);
    lcd.print(row1);
    lastLcdRow1 = row1;
  }
}

// ===================== MQTT PUBLISH =====================
void publishStatus(const String& eventMsg = "") {
  if (eventMsg.length() > 0) {
    lastEventText = eventMsg;
  }
  if (!mqtt.connected()) return;

  StaticJsonDocument<300> doc;
  doc["lock"]    = isLocked ? "LOCKED" : "UNLOCKED";
  doc["armed"]   = isArmed;
  doc["alarm"]   = alarmActive;
  doc["motion"]  = lastPirState;
  doc["event"]   = lastEventText;

  char buffer[300];
  serializeJson(doc, buffer, sizeof(buffer));
  mqtt.publish(TOPIC_STATUS, buffer);

  if (eventMsg.length() > 0) {
    mqtt.publish(TOPIC_LOG, eventMsg.c_str());
  }
}

// ===================== AKSI PINTU & KEAMANAN =====================
bool isNumericPin(const String& s) {
  if (s.length() < 4 || s.length() > 8) return false;
  for (size_t i = 0; i < s.length(); i++) {
    if (!isDigit(s[i])) return false;
  }
  return true;
}

void setDoorLock(bool lockState, const String& source) {
  isLocked = lockState;
  lockServo.write(isLocked ? SERVO_LOCKED_ANGLE : SERVO_UNLOCKED_ANGLE);

  if (!isLocked) {
    alarmActive = false;
    buzzerTone(BUZZER_PIN, 0);
    failedAttempts = 0;
    triggerShortBeep(2000, 180);
    showLcdNotice("PINTU TERBUKA", "Akses: " + source);
    publishStatus(source + ": Pintu UNLOCKED");
  } else {
    triggerShortBeep(1200, 150);
    showLcdNotice("PINTU TERKUNCI", "Oleh: " + source);
    publishStatus(source + ": Pintu LOCKED");
  }
}

void setArmedMode(bool armed, const String& source) {
  isArmed = armed;
  if (!isArmed && alarmActive) {
    alarmActive = false;
    buzzerTone(BUZZER_PIN, 0);
  }
  triggerShortBeep(isArmed ? 1800 : 900, 150);
  showLcdNotice(isArmed ? "MODE: ARMED" : "MODE: DISARMED", "Oleh: " + source);
  publishStatus(source + ": Mode diubah ke " + String(isArmed ? "ARMED" : "DISARMED"));
}

void verifyPinAttempt(const String& candidate, const String& source) {
  if (candidate == currentPin) {
    failedAttempts = 0;
    setDoorLock(false, source + " (PIN OK)");
  } else {
    failedAttempts++;
    triggerErrorBeeps(3);
    showLcdNotice("PIN SALAH!", "Coba ke-" + String(failedAttempts) + "/3");
    String msg = source + ": PIN SALAH (percobaan " + String(failedAttempts) + "/3)";
    if (failedAttempts >= 3) {
      alarmActive = true;
      msg = source + ": 3x PIN SALAH -> ALARM AKTIF!";
    }
    publishStatus(msg);
  }
}

void changePinRequest(const String& oldPin, const String& newPin, const String& source) {
  if (oldPin != currentPin) {
    triggerErrorBeeps(2);
    showLcdNotice("GANTI PIN GAGAL", "PIN lama salah!");
    publishStatus(source + ": Ganti PIN GAGAL (PIN lama tidak cocok)");
    return;
  }
  if (!isNumericPin(newPin)) {
    triggerErrorBeeps(2);
    showLcdNotice("GANTI PIN GAGAL", "Harus 4-8 angka");
    publishStatus(source + ": Ganti PIN GAGAL (format harus 4-8 digit angka)");
    return;
  }
  currentPin = newPin;
  triggerShortBeep(2400, 220);
  showLcdNotice("PIN BERHASIL", "DIGANTI!");
  publishStatus(source + ": PIN berhasil diganti (" + String(newPin.length()) + " digit)");
}

// ===================== MQTT CALLBACK =====================
void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  String t(topic);
  String msg;
  msg.reserve(length);
  for (unsigned int i = 0; i < length; i++) {
    msg += (char)payload[i];
  }
  msg.trim();

  Serial.print("[MQTT RX] ");
  Serial.print(t);
  Serial.print(" => ");
  Serial.println(msg);

  if (t == TOPIC_CMD_LOCK) {
    String upper = msg;
    upper.toUpperCase();
    if (upper == "LOCK" || upper == "0") {
      setDoorLock(true, "Dashboard");
    } else if (upper == "UNLOCK" || upper == "1") {
      setDoorLock(false, "Dashboard");
    }
  } else if (t == TOPIC_CMD_ARMED) {
    String upper = msg;
    upper.toUpperCase();
    bool arm = (upper == "ARMED" || upper == "TRUE" || upper == "1" || upper == "ON");
    setArmedMode(arm, "Dashboard");
  } else if (t == TOPIC_CMD_RESET) {
    alarmActive = false;
    buzzerTone(BUZZER_PIN, 0);
    failedAttempts = 0;
    showLcdNotice("ALARM DIMATIKAN", "Oleh: Dashboard");
    publishStatus("Dashboard: Alarm dimatikan/reset");
  } else if (t == TOPIC_CMD_VERIFY) {
    String pinToCheck = msg;
    if (msg.startsWith("{")) {
      StaticJsonDocument<128> doc;
      if (!deserializeJson(doc, msg) && doc.containsKey("pin")) {
        pinToCheck = doc["pin"].as<String>();
      }
    }
    pinToCheck.trim();
    verifyPinAttempt(pinToCheck, "Dashboard");
  } else if (t == TOPIC_CMD_PIN) {
    String oldP = "";
    String newP = "";
    if (msg.startsWith("{")) {
      StaticJsonDocument<192> doc;
      if (!deserializeJson(doc, msg)) {
        oldP = String((const char*)(doc["oldPin"] | ""));
        newP = String((const char*)(doc["newPin"] | ""));
      }
    } else {
      int sep = msg.indexOf(':');
      if (sep > 0) {
        oldP = msg.substring(0, sep);
        newP = msg.substring(sep + 1);
      }
    }
    oldP.trim();
    newP.trim();
    changePinRequest(oldP, newP, "Dashboard");
  }
}

// ===================== KONEKSI WIFI & MQTT NON-BLOCKING =====================
void maintainConnections() {
  unsigned long now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    if (now - lastWifiAttempt >= 5000) {
      lastWifiAttempt = now;
      Serial.println("[WiFi] Menghubungkan ke Wokwi-GUEST...");
      WiFi.begin(WIFI_SSID, WIFI_PASS, 6);
    }
    return;
  }

  if (!mqtt.connected()) {
    if (now - lastMqttAttempt >= 3000) {
      lastMqttAttempt = now;
      String clientId = "esp32-door-" + String((uint32_t)ESP.getEfuseMac(), HEX) + "-" + String(random(1000, 9999));
      Serial.print("[MQTT] Menghubungkan sebagai ");
      Serial.println(clientId);

      if (mqtt.connect(clientId.c_str())) {
        Serial.println("[MQTT] Terhubung ke HiveMQ!");
        mqtt.subscribe(TOPIC_CMD_LOCK);
        mqtt.subscribe(TOPIC_CMD_ARMED);
        mqtt.subscribe(TOPIC_CMD_VERIFY);
        mqtt.subscribe(TOPIC_CMD_PIN);
        mqtt.subscribe(TOPIC_CMD_RESET);
        publishStatus("ESP32 Smart Door Lock terhubung ke MQTT");
      } else {
        Serial.print("[MQTT] Gagal, rc=");
        Serial.println(mqtt.state());
      }
    }
  } else {
    mqtt.loop();
  }
}

// ===================== HANDLE KEYPAD & PIR =====================
void handleKeypad() {
  char key = keypad.getKey();
  if (!key) return;

  Serial.print("[KEYPAD] ");
  Serial.println(key);

  if (key >= '0' && key <= '9') {
    if (enteredPin.length() < 8) {
      enteredPin += key;
      triggerShortBeep(1600, 60);
    }
  } else if (key == '*') {
    if (enteredPin.length() > 0) {
      enteredPin = "";
      triggerShortBeep(900, 80);
    } else {
      setDoorLock(true, "Keypad");
    }
  } else if (key == '#') {
    if (enteredPin.length() > 0) {
      String candidate = enteredPin;
      enteredPin = "";
      verifyPinAttempt(candidate, "Keypad");
    }
  } else if (key == 'A') {
    setArmedMode(!isArmed, "Keypad");
  }
}

void handlePir() {
  bool motionNow = (digitalRead(PIR_PIN) == HIGH);
  if (motionNow != lastPirState) {
    lastPirState = motionNow;
    if (motionNow && isArmed && !alarmActive) {
      alarmActive = true;
      publishStatus("ALARM! PIR mendeteksi gerakan saat mode ARMED!");
    } else if (motionNow && !isArmed) {
      publishStatus("PIR mendeteksi gerakan (mode Disarmed)");
    } else {
      publishStatus();
    }
  }
}

// ===================== SETUP & LOOP =====================
void setup() {
  Serial.begin(115200);
  randomSeed(micros());

  pinMode(PIR_PIN, INPUT);
  buzzerInit(BUZZER_PIN);

  ESP32PWM::allocateTimer(0);
  lockServo.setPeriodHertz(50);
  lockServo.attach(SERVO_PIN, 500, 2400);
  lockServo.write(SERVO_LOCKED_ANGLE);

  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  showLcdNotice("SMART DOOR LOCK", "Connecting...", 2000);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS, 6);
  lastWifiAttempt = millis();

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(512);
  mqtt.setCallback(onMqttMessage);
}

void loop() {
  maintainConnections();
  handleKeypad();
  handlePir();
  updateBuzzer();
  updateLcd();

  unsigned long now = millis();
  if (mqtt.connected() && now - lastStatusPublish >= 3000) {
    lastStatusPublish = now;
    publishStatus();
  }
}
