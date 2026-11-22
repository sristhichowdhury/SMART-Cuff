#include <ArduinoBLE.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

// BLE UUIDs
const char IMU_UUID[] = "E6A70111-5C9F-4E38-93D9-2A10484F237C";
const char THRESHOLD_UUID[] = "E6A70112-5C9F-4E38-93D9-2A10484F237C";
const char ACK_UUID[] = "E6A70113-5C9F-4E38-93D9-2A10484F237C";

BLEDevice sender;

BLECharacteristic emgChar;
BLECharacteristic tempChar;
BLECharacteristic imuChar;
BLECharacteristic thresholdChar;
BLECharacteristic thresholdAckChar;

bool scanning = false;
bool connected = false;
bool imuSubscribed = false;
bool ackSubscribed = false;

// Outputs
const int ledPin = 6;
const int buzzerPin = 8;
const int BUZZER_HZ = 4000;

bool ledOn = false;
bool buzzerOn = false;

// Runtime EMG thresholds
float EMG_ON_V = 0.70f;
float EMG_OFF_V = 0.60f;

// Runtime temperature threshold
float TEMP_THRESHOLD_C = 23.0f;

// EMG rolling average
const uint8_t EMG_WINDOW_SIZE = 2;

float emgBuffer[2] = {0};
float emgSum = 0;
float emgMean = 0;

uint8_t emgCount = 0;
uint8_t emgIndex = 0;

uint32_t lastEmgMs = 0;
bool emgValid = false;
bool emgFlag = false;

// Temperature
float tempC = 0;
uint32_t lastTempMs = 0;
bool tempValid = false;
bool tempFlag = false;

// IMU
float angleDeg = 0;
float gyroRadS = 0;
float accelDev = 0;

uint32_t lastImuMs = 0;
bool imuValid = false;

bool angleFlag = false;
bool gyroFlag = false;
bool accelFlag = false;

bool imuViolation = false;
bool systemViolation = false;
bool soundViolation = false;

// Diagnostics
uint16_t lastSeq = 0;
bool seqSeen = false;

uint32_t imuSkippedPackets = 0;
uint32_t emgPackets = 0;
uint32_t imuPackets = 0;

// Threshold acknowledgment
uint8_t pendingSequence = 0;
bool awaitingSenderAck = false;

// Reset EMG
void resetEMG() {
  emgCount = 0;
  emgIndex = 0;
  emgSum = 0;
  emgMean = 0;
  emgFlag = false;
  emgValid = false;
  lastEmgMs = 0;
}

// Reset BLE
void resetRemote() {
  connected = false;
  imuSubscribed = false;
  ackSubscribed = false;

  resetEMG();

  tempValid = false;
  tempFlag = false;
  imuValid = false;

  angleFlag = false;
  gyroFlag = false;
  accelFlag = false;

  seqSeen = false;
  awaitingSenderAck = false;

  sender = BLEDevice();

  emgChar = BLECharacteristic();
  tempChar = BLECharacteristic();
  imuChar = BLECharacteristic();
  thresholdChar = BLECharacteristic();
  thresholdAckChar = BLECharacteristic();
}

// Start scan — original working scan method
void startScanning() {
  if (!scanning) {
    BLE.scanForUuid("180C");
    scanning = true;
    Serial.println("BLE: Scanning for MKR-SENDER");
  }
}

// EMG
void receiveEMG() {
  if (emgChar.valueLength() != 4) return;

  uint8_t data[4];

  if (emgChar.readValue(data, sizeof(data)) != 4) return;

  float candidate;
  memcpy(&candidate, data, 4);

  if (
    !isfinite(candidate) ||
    candidate < 0.0f ||
    candidate > 3.3f
  ) return;

  lastEmgMs = millis();
  emgPackets++;

  if (emgCount == EMG_WINDOW_SIZE) {
    emgSum -= emgBuffer[emgIndex];
  } else {
    emgCount++;
  }

  emgBuffer[emgIndex] = candidate;
  emgSum += candidate;

  emgIndex = (emgIndex + 1) % EMG_WINDOW_SIZE;
  emgMean = emgSum / emgCount;

  if (emgCount == EMG_WINDOW_SIZE) {
    emgValid = true;

    if (!emgFlag && emgMean >= EMG_ON_V) {
      emgFlag = true;
    } else if (emgFlag && emgMean <= EMG_OFF_V) {
      emgFlag = false;
    }
  }
}

// Temperature
void receiveTemp() {
  if (tempChar.valueLength() != 4) return;

  uint8_t data[4];

  if (tempChar.readValue(data, sizeof(data)) != 4) return;

  float candidate;
  memcpy(&candidate, data, 4);

  if (
    !isfinite(candidate) ||
    candidate < -20 ||
    candidate > 80
  ) return;

  tempC = candidate;
  tempValid = true;
  lastTempMs = millis();

  tempFlag = (tempC >= TEMP_THRESHOLD_C);
}

// IMU
void receiveIMU() {
  if (imuChar.valueLength() != 16) return;

  uint8_t data[16];

  if (imuChar.readValue(data, sizeof(data)) != 16) return;

  float a, g, d;

  memcpy(&a, data, 4);
  memcpy(&g, data + 4, 4);
  memcpy(&d, data + 8, 4);

  uint16_t seq =
    (uint16_t)data[14] |
    ((uint16_t)data[15] << 8);

  if (seqSeen) {
    imuSkippedPackets += (uint16_t)(seq - lastSeq - 1);
  }

  lastSeq = seq;
  seqSeen = true;

  imuPackets++;
  lastImuMs = millis();

  imuValid =
    (data[13] == 1) &&
    isfinite(a) &&
    isfinite(g) &&
    isfinite(d) &&
    a >= 0 && a <= 180 &&
    g >= 0 &&
    d >= 0;

  if (imuValid) {
    angleDeg = a;
    gyroRadS = g;
    accelDev = d;

    angleFlag = (data[12] & 0x01) != 0;
    gyroFlag = (data[12] & 0x02) != 0;
    accelFlag = (data[12] & 0x04) != 0;
  } else {
    angleFlag = false;
    gyroFlag = false;
    accelFlag = false;
  }
}

// Handle sender's threshold acknowledgment
void checkSenderAck() {
  if (!awaitingSenderAck || !ackSubscribed) return;

  if (!thresholdAckChar.valueUpdated()) return;

  uint8_t ack = 0;

  if (thresholdAckChar.readValue(&ack, 1) != 1) return;

  if (ack == pendingSequence) {
    awaitingSenderAck = false;

    Serial.print("THRESHOLD_ACK,");
    Serial.println(ack);
  }
}

// Serial command format:
// SET,sequence,emg_on,emg_off,angle_on,angle_off,
// gyro_on,gyro_off,accel_on,accel_off,temp_on
void processSerialCommand(char *line) {
  if (strncmp(line, "SET,", 4) != 0) return;

  char *token = strtok(line, ",");
  token = strtok(NULL, ",");

  if (!token) return;

  uint8_t sequence = (uint8_t)atoi(token);

  float values[9];

  for (int i = 0; i < 9; i++) {
    token = strtok(NULL, ",");

    if (!token) {
      Serial.print("THRESHOLD_ERROR,");
      Serial.print(sequence);
      Serial.println(",Missing values");
      return;
    }

    char *endPtr;
    values[i] = strtof(token, &endPtr);

    if (endPtr == token || !isfinite(values[i])) {
      Serial.print("THRESHOLD_ERROR,");
      Serial.print(sequence);
      Serial.println(",Invalid number");
      return;
    }
  }

  float emgOn = values[0];
  float emgOff = values[1];

  float angleOn = values[2];
  float angleOff = values[3];

  float gyroOn = values[4];
  float gyroOff = values[5];

  float accelOn = values[6];
  float accelOff = values[7];

  float tempOn = values[8];

  if (
    emgOn <= emgOff ||
    angleOn <= angleOff ||
    gyroOn <= gyroOff ||
    accelOn <= accelOff ||
    emgOn > 3.3f ||
    angleOn > 180.0f ||
    gyroOn > 65.0f ||
    accelOn > 65.0f ||
    tempOn < -20.0f ||
    tempOn > 80.0f
  ) {
    Serial.print("THRESHOLD_ERROR,");
    Serial.print(sequence);
    Serial.println(",Threshold validation failed");
    return;
  }

  if (!sender || !sender.connected()) {
    Serial.print("THRESHOLD_ERROR,");
    Serial.print(sequence);
    Serial.println(",Sender not connected");
    return;
  }

  if (!thresholdChar || !thresholdChar.canWrite()) {
    Serial.print("THRESHOLD_ERROR,");
    Serial.print(sequence);
    Serial.println(",Sender threshold characteristic unavailable");
    return;
  }

  // Prepare IMU threshold packet.
  uint8_t packet[13];

  packet[0] = sequence;

  uint16_t angleOnRaw = (uint16_t)roundf(angleOn * 10.0f);
  uint16_t angleOffRaw = (uint16_t)roundf(angleOff * 10.0f);

  uint16_t gyroOnRaw = (uint16_t)roundf(gyroOn * 1000.0f);
  uint16_t gyroOffRaw = (uint16_t)roundf(gyroOff * 1000.0f);

  uint16_t accelOnRaw = (uint16_t)roundf(accelOn * 1000.0f);
  uint16_t accelOffRaw = (uint16_t)roundf(accelOff * 1000.0f);

  memcpy(packet + 1, &angleOnRaw, 2);
  memcpy(packet + 3, &angleOffRaw, 2);
  memcpy(packet + 5, &gyroOnRaw, 2);
  memcpy(packet + 7, &gyroOffRaw, 2);
  memcpy(packet + 9, &accelOnRaw, 2);
  memcpy(packet + 11, &accelOffRaw, 2);

  // Send IMU thresholds to sender first.
  if (!thresholdChar.writeValue(packet, sizeof(packet))) {
    Serial.print("THRESHOLD_ERROR,");
    Serial.print(sequence);
    Serial.println(",BLE write failed");
    return;
  }

  // Apply local receiver thresholds.
  EMG_ON_V = emgOn;
  EMG_OFF_V = emgOff;
  TEMP_THRESHOLD_C = tempOn;

  // Re-evaluate current readings using new settings.
  if (emgValid) {
    if (emgMean >= EMG_ON_V) emgFlag = true;
    else if (emgMean <= EMG_OFF_V) emgFlag = false;
  }

  if (tempValid) {
    tempFlag = (tempC >= TEMP_THRESHOLD_C);
  }

  pendingSequence = sequence;
  awaitingSenderAck = true;

  Serial.print("THRESHOLD_SENT,");
  Serial.println(sequence);
}

// Read serial input without blocking BLE
void serviceSerial() {
  static char input[220];
  static uint8_t index = 0;

  while (Serial.available()) {
    char c = Serial.read();

    if (c == '\n' || c == '\r') {
      if (index > 0) {
        input[index] = '\0';
        processSerialCommand(input);
        index = 0;
      }
    } else if (index < sizeof(input) - 1) {
      input[index++] = c;
    } else {
      index = 0;
    }
  }
}

// BLE connection and reception
void serviceBLE() {
  BLE.poll();

  if (!sender) {
    BLEDevice candidate = BLE.available();

    if (!candidate) return;

    if (
      !candidate.hasLocalName() ||
      candidate.localName() != "MKR-SENDER"
    ) return;

    BLE.stopScan();
    scanning = false;
    sender = candidate;

    Serial.println("BLE: Found MKR-SENDER; connecting...");

    if (!sender.connect() || !sender.discoverAttributes()) {
      Serial.println("BLE: Connect/discover failed");
      sender.disconnect();
      resetRemote();
      startScanning();
      return;
    }

    emgChar = sender.characteristic("2A56");
    tempChar = sender.characteristic("2A57");
    imuChar = sender.characteristic(IMU_UUID);

    thresholdChar = sender.characteristic(THRESHOLD_UUID);
    thresholdAckChar = sender.characteristic(ACK_UUID);

    if (
      !emgChar ||
      !emgChar.canSubscribe() ||
      !emgChar.subscribe() ||
      !tempChar ||
      !tempChar.canSubscribe() ||
      !tempChar.subscribe()
    ) {
      Serial.println("BLE: EMG/temperature subscription failed");
      sender.disconnect();
      resetRemote();
      startScanning();
      return;
    }

    imuSubscribed =
      imuChar &&
      imuChar.canSubscribe() &&
      imuChar.subscribe();

    ackSubscribed =
      thresholdAckChar &&
      thresholdAckChar.canSubscribe() &&
      thresholdAckChar.subscribe();

    if (!thresholdChar || !thresholdChar.canWrite()) {
      Serial.println("BLE: Threshold write characteristic unavailable");
    }

    connected = true;

    Serial.println(imuSubscribed
      ? "BLE: IMU subscribed"
      : "BLE: IMU unavailable");

    Serial.println(ackSubscribed
      ? "BLE: Threshold ACK subscribed"
      : "BLE: Threshold ACK unavailable");

    Serial.println("BLE: Connected to MKR-SENDER");
  }

  if (!sender.connected()) {
    Serial.println("BLE: Sender disconnected; scanning again");
    resetRemote();
    startScanning();
    return;
  }

  if (emgChar.valueUpdated()) receiveEMG();
  if (tempChar.valueUpdated()) receiveTemp();

  if (imuSubscribed && imuChar.valueUpdated()) {
    receiveIMU();
  }

  checkSenderAck();
}

// Outputs
void updateOutputs() {
  imuViolation = angleFlag || gyroFlag || accelFlag;

  systemViolation = imuViolation || emgFlag || tempFlag;
  soundViolation = imuViolation || emgFlag;

  if (systemViolation != ledOn) {
    ledOn = systemViolation;
    digitalWrite(ledPin, ledOn ? HIGH : LOW);
  }

  if (soundViolation != buzzerOn) {
    buzzerOn = soundViolation;

    if (buzzerOn) tone(buzzerPin, BUZZER_HZ);
    else noTone(buzzerPin);
  }
}

// Serial status
void printStatus() {
  static uint32_t lastPrint = 0;

  uint32_t now = millis();

  if ((uint32_t)(now - lastPrint) < 800) return;

  lastPrint = now;

  Serial.print("ANGLE=");
  if (imuValid) Serial.print(angleDeg, 1);
  else Serial.print("NA");

  Serial.print(" GYRO=");
  if (imuValid) Serial.print(gyroRadS, 2);
  else Serial.print("NA");

  Serial.print(" ACCDEV=");
  if (imuValid) Serial.print(accelDev, 2);
  else Serial.print("NA");

  Serial.print(" EMG=");
  if (emgValid) Serial.print(emgMean, 2);
  else Serial.print("NA");

  Serial.print(" TEMP=");
  if (tempValid) Serial.print(tempC, 1);
  else Serial.print("NA");

  Serial.print(" | FLAGS ANG=");
  Serial.print(angleFlag);

  Serial.print(" GYR=");
  Serial.print(gyroFlag);

  Serial.print(" ACC=");
  Serial.print(accelFlag);

  Serial.print(" EMG=");
  Serial.print(emgFlag);

  Serial.print(" TMP=");
  Serial.print(tempFlag);

  Serial.print(" | BLE=");
  Serial.print(connected ? "OK" : "NO");

  Serial.print(" IMU=");
  Serial.print(imuValid ? "OK" : "NA");

  Serial.print(" | LED=");
  Serial.print(ledOn ? "ON" : "OFF");

  Serial.print(" SOUND=");
  Serial.println(buzzerOn ? "ON" : "OFF");
}

void setup() {
  Serial.begin(115200);

  uint32_t started = millis();

  while (!Serial && (uint32_t)(millis() - started) < 4000) {
    delay(10);
  }

  pinMode(ledPin, OUTPUT);
  pinMode(buzzerPin, OUTPUT);

  digitalWrite(ledPin, LOW);
  noTone(buzzerPin);

  Serial.println("SMARTCUFF RECEIVER: BLE only");
  Serial.println("IMU is connected to SENDER");
  Serial.println("LED: ALL sensors");
  Serial.println("BUZZER: IMU + EMG only");

  if (!BLE.begin()) {
    Serial.println("ERROR: BLE initialization failed");
    while (true) delay(100);
  }

  startScanning();
}

void loop() {
  serviceSerial();
  serviceBLE();

  uint32_t now = millis();

  if (
    emgValid &&
    (uint32_t)(now - lastEmgMs) > 1000
  ) {
    resetEMG();
  }

  if (
    tempValid &&
    (uint32_t)(now - lastTempMs) > 2000
  ) {
    tempValid = false;
    tempFlag = false;
  }

  if (
    imuValid &&
    (uint32_t)(now - lastImuMs) > 500
  ) {
    imuValid = false;
    angleFlag = false;
    gyroFlag = false;
    accelFlag = false;
  }

  updateOutputs();
  printStatus();

  static uint32_t lastDiag = 0;

  if ((uint32_t)(now - lastDiag) >= 20000) {
    lastDiag = now;

    Serial.print("RECEIVER /20s: EMG packets=");
    Serial.print(emgPackets);

    Serial.print(" IMU packets=");
    Serial.print(imuPackets);

    Serial.print(" IMU skipped=");
    Serial.println(imuSkippedPackets);

    emgPackets = 0;
    imuPackets = 0;
    imuSkippedPackets = 0;
  }
}