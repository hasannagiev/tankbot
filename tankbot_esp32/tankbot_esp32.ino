/*
  TankBot — ESP32 + L298N (və ya TB6612FNG) tank idarəsi, Bluetooth LE ilə
  ---------------------------------------------------------------------------
  Telefon (Chrome, Web Bluetooth) bu lövhəyə "Nordic UART" BLE servisi üzərindən
  qısa mətn əmrləri göndərir. Hər əmr bir sətirdir:

    M <sol> <sag> <ms>   Motorlar: sol və sağ tırtıl sürəti -255..255,
                         ms = neçə millisaniyə hərəkət etsin (1..3000).
                         Vaxt bitəndə robot ÖZÜ dayanır.
    S                    Dərhal dayan
    P                    Yoxlama: robot "PONG" cavabı göndərir

  Təhlükəsizlik:
    - Hər hərəkətin maksimum müddəti 3 saniyədir (MAX_MS).
    - Bluetooth bağlantısı qopsa, motorlar dərhal dayanır.
    - Bütün motor idarəsi tək yerdən (loop) gedir, BLE callback yalnız növbəyə yazır.

  Lövhə: ESP32 DevKit (WROOM-32). Arduino IDE-də "ESP32 Dev Module" seç.
  (ESP32-S2-də Bluetooth yoxdur. ESP32-S3/C3-də pinləri dəyişmək lazım ola bilər.)

  Test: Serial Monitor (115200) açıb "M 150 150 1000" yaz — robot 1 san irəli gedəcək.
*/

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

// ---------------- Pinlər ----------------
// L298N: ENA/ENB üzərindəki jumper-ləri çıxart, ENA/ENB-ni bu PWM pinlərə bağla.
const int ENA = 32;  // sol motor sürəti (PWM)
const int IN1 = 26;  // sol motor istiqaməti
const int IN2 = 27;
const int ENB = 33;  // sağ motor sürəti (PWM)
const int IN3 = 18;  // sağ motor istiqaməti
const int IN4 = 19;

// "İrəli" əmrində tırtıl geri fırlanırsa, həmin tərəfi true et
// (və ya motorun iki telinin yerini dəyiş).
const bool INVERT_LEFT  = false;
const bool INVERT_RIGHT = false;

// Bir əmrin maksimum müddəti (ms)
const uint32_t MAX_MS = 3000;

// Bluetooth adı — telefondakı səhifə "TankBot" ilə başlayan cihazı axtarır
const char* BLE_NAME = "TankBot";

// Nordic UART Service (NUS) UUID-ləri
#define NUS_SERVICE_UUID "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
#define NUS_RX_UUID      "6e400002-b5a3-f393-e0a9-e50e24dcca9e"  // telefon -> robot
#define NUS_TX_UUID      "6e400003-b5a3-f393-e0a9-e50e24dcca9e"  // robot -> telefon

// ---------------- Vəziyyət ----------------
struct Cmd {
  char type;      // 'M', 'S', 'P'
  int16_t left;
  int16_t right;
  uint16_t ms;
};

QueueHandle_t cmdQueue;
BLEServer* bleServer = nullptr;
BLECharacteristic* txChar = nullptr;
volatile bool bleConnected = false;
volatile bool restartAdvertising = false;

bool moving = false;
uint32_t moveStartedAt = 0;
uint32_t moveDuration = 0;

// ---------------- Motorlar ----------------
void setSide(int enPin, int inA, int inB, int speed, bool invert) {
  if (invert) speed = -speed;
  speed = constrain(speed, -255, 255);
  if (speed > 0) {
    digitalWrite(inA, HIGH);
    digitalWrite(inB, LOW);
  } else if (speed < 0) {
    digitalWrite(inA, LOW);
    digitalWrite(inB, HIGH);
  } else {
    digitalWrite(inA, LOW);
    digitalWrite(inB, LOW);
  }
  analogWrite(enPin, abs(speed));
}

void drive(int left, int right) {
  setSide(ENA, IN1, IN2, left, INVERT_LEFT);
  setSide(ENB, IN3, IN4, right, INVERT_RIGHT);
}

void stopMotors() {
  drive(0, 0);
  moving = false;
}

void notifyPhone(const char* msg) {
  if (bleConnected && txChar != nullptr) {
    txChar->setValue((uint8_t*)msg, strlen(msg));
    txChar->notify();
  }
}

// ---------------- Əmrlərin oxunması ----------------
// Bir sətri təhlil edib növbəyə qoyur (BLE callback-dən də, Serial-dan da çağırılır).
void parseLine(const char* line) {
  while (*line == ' ' || *line == '\r' || *line == '\n') line++;
  if (*line == '\0') return;

  Cmd cmd = {0, 0, 0, 0};
  char c = (char)toupper((unsigned char)line[0]);

  if (c == 'M') {
    int l = 0, r = 0;
    long ms = 0;
    if (sscanf(line + 1, "%d %d %ld", &l, &r, &ms) != 3) return;
    if (ms < 0) ms = 0;
    if (ms > (long)MAX_MS) ms = MAX_MS;
    cmd.type = 'M';
    cmd.left = (int16_t)constrain(l, -255, 255);
    cmd.right = (int16_t)constrain(r, -255, 255);
    cmd.ms = (uint16_t)ms;
  } else if (c == 'S') {
    cmd.type = 'S';
  } else if (c == 'P') {
    cmd.type = 'P';
  } else {
    return;
  }

  if (cmd.type == 'S') {
    // Dayan əmri növbəni keçsin: köhnə əmrləri sil
    xQueueReset(cmdQueue);
  }
  xQueueSend(cmdQueue, &cmd, 0);
}

// Bir BLE paketi bir neçə sətir ola bilər — hər birini ayrıca emal et
void parseChunk(const char* data, size_t len) {
  char line[48];
  size_t n = 0;
  for (size_t i = 0; i < len; i++) {
    char ch = data[i];
    if (ch == '\n' || ch == ';') {
      line[n] = '\0';
      parseLine(line);
      n = 0;
    } else if (n < sizeof(line) - 1) {
      line[n++] = ch;
    }
  }
  if (n > 0) {
    line[n] = '\0';
    parseLine(line);
  }
}

// ---------------- BLE callback-ləri ----------------
class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer* s) override {
    bleConnected = true;
  }
  void onDisconnect(BLEServer* s) override {
    bleConnected = false;
    restartAdvertising = true;
    Cmd stopCmd = {'S', 0, 0, 0};
    xQueueReset(cmdQueue);
    xQueueSend(cmdQueue, &stopCmd, 0);
  }
};

class RxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    // ESP32 core 2.x std::string, 3.x isə String qaytarır — c_str() hər ikisində var
    String value = String(c->getValue().c_str());
    parseChunk(value.c_str(), value.length());
  }
};

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);

  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT);
  pinMode(IN4, OUTPUT);
  pinMode(ENA, OUTPUT);
  pinMode(ENB, OUTPUT);
  stopMotors();

  cmdQueue = xQueueCreate(16, sizeof(Cmd));

  BLEDevice::init(BLE_NAME);
  bleServer = BLEDevice::createServer();
  bleServer->setCallbacks(new ServerCallbacks());

  BLEService* service = bleServer->createService(NUS_SERVICE_UUID);

  txChar = service->createCharacteristic(NUS_TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  txChar->addDescriptor(new BLE2902());

  BLECharacteristic* rxChar = service->createCharacteristic(
      NUS_RX_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rxChar->setCallbacks(new RxCallbacks());

  service->start();

  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();

  Serial.println("TankBot hazirdir. Bluetooth gozleyir...");
}

void loop() {
  Cmd cmd;
  while (xQueueReceive(cmdQueue, &cmd, 0) == pdTRUE) {
    if (cmd.type == 'M') {
      if (cmd.ms == 0 || (cmd.left == 0 && cmd.right == 0)) {
        stopMotors();
      } else {
        drive(cmd.left, cmd.right);
        moving = true;
        moveStartedAt = millis();
        moveDuration = cmd.ms;
      }
    } else if (cmd.type == 'S') {
      stopMotors();
    } else if (cmd.type == 'P') {
      notifyPhone("PONG");
    }
  }

  // Avtomatik dayanma (müddət bitdi)
  if (moving && (millis() - moveStartedAt >= moveDuration)) {
    stopMotors();
    notifyPhone("DONE");
  }

  // Bağlantı qopandan sonra yenidən görünən ol
  if (restartAdvertising) {
    restartAdvertising = false;
    delay(200);
    BLEDevice::startAdvertising();
    Serial.println("Baglanti qopdu, yeniden gozleyir...");
  }

  // Serial Monitor-dan test əmrləri
  if (Serial.available()) {
    String line = Serial.readStringUntil('\n');
    parseLine(line.c_str());
  }

  delay(5);
}
