#include <ArduinoBLE.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <Wire.h>
#include <math.h>
#include <string.h>

// BLE
const char IMU_UUID[] = "E6A70111-5C9F-4E38-93D9-2A10484F237C";
const char THRESHOLD_UUID[] = "E6A70112-5C9F-4E38-93D9-2A10484F237C";
const char ACK_UUID[] = "E6A70113-5C9F-4E38-93D9-2A10484F237C";

BLEService dataService("180C");

BLECharacteristic emgChar("2A56", BLERead | BLENotify, 4);
BLECharacteristic tempChar("2A57", BLERead | BLENotify, 4);
BLECharacteristic imuChar(IMU_UUID, BLERead | BLENotify, 16);

BLECharacteristic thresholdChar(THRESHOLD_UUID, BLEWrite, 13);
BLECharacteristic thresholdAckChar(ACK_UUID, BLERead | BLENotify, 1);

// EMG
const uint32_t EMG_PERIOD_US = 500;
const uint8_t EMG_SAMPLES_PER_PACKET = 40;
const float ADC_SCALE = 3.3f / 4095.0f;

uint32_t nextEmgUs = 0;
uint32_t emgSumADC = 0;
uint8_t emgSampleCount = 0;

float emgVoltage = 0;
uint32_t emgSamples = 0;
uint32_t emgMissed = 0;
uint32_t emgPacketsSent = 0;

// Thermistor
const int thermPin = A1;
const float FIXED_R = 10000.0f;
const float R25 = 10000.0f;
const float BETA = 3950.0f;
const float T25_C = 25.0f;

uint32_t lastTempMs = 0;
const uint32_t TEMP_PERIOD_MS = 500;
float tempC = NAN;

// Dual GY-87 IMUs on PCA9548A multiplexer:
// IMU 1 (torso/reference) -> channel 0; IMU 3 (arm) -> channel 1.
// The validated algorithm measures relative SINGLE-AXIS (Y) movement.
const uint8_t MUX_ADDRESS = 0x70;
const uint8_t IMU_COUNT = 2;
const uint16_t GYRO_CAL_SAMPLES = 500;
const uint16_t ZERO_SAMPLES = 100;
const uint32_t IMU_PERIOD_US = 20000UL;
const float FILTER_TAU_S = 0.75f;

Adafruit_MPU6050 mpu1;
Adafruit_MPU6050 mpu3;
Adafruit_MPU6050* imus[IMU_COUNT] = {&mpu1, &mpu3};
bool imuAvailable = false;

// Final six-position accelerometer calibrations from dual-IMU bench work.
// [0] IMU 1/channel 0; [1] IMU 3/channel 1.
const float accelBias[IMU_COUNT][3] = {
  {-0.078770f,  0.002367f, -1.949346f},
  { 0.142867f, -0.042158f,  0.179714f}
};
const float accelScale[IMU_COUNT][3] = {
  {0.999452f, 1.000931f, 0.994103f},
  {0.996251f, 1.003526f, 0.994354f}
};

struct Vector3 {
  float x, y, z;
};
struct ImuReading {
  Vector3 accel;
  Vector3 gyro;
};
Vector3 gyroBias[IMU_COUNT] = {};
Vector3 zeroAccel[IMU_COUNT] = {};
float angleAccel[IMU_COUNT] = {0, 0};
float angleFused[IMU_COUNT] = {0, 0};
float restAccelMagnitude = 9.81f;

// Values carried in the EXISTING 16-byte BLE IMU packet.
float angleDeg = 0;     // |fused arm-to-torso 1D angle| in degrees
float gyroRadS = 0;     // |relative angular rate about Y| in rad/s
float accelDev = 0;     // |IMU 3 |accel| - stationary baseline| in m/s^2

uint32_t lastImuUs = 0;
uint32_t lastImuSendMs = 0;
uint32_t imuSamples = 0;
uint32_t imuMissed = 0;
uint16_t imuSequence = 0;

// Runtime thresholds: updated wirelessly
float ANGLE_ON = 30.0f;
float ANGLE_OFF = 25.0f;
float GYRO_ON = 1.5f;
float GYRO_OFF = 1.0f;
float ACCEL_ON = 1.5f;
float ACCEL_OFF = 0.8f;

struct LimitState {
  bool active = false;
  bool pending = false;
  uint32_t since = 0;
};

LimitState angleState;
LimitState gyroState;
LimitState accelState;

bool angleFlag = false;
bool gyroFlag = false;
bool accelFlag = false;

void updateLimit(
  LimitState &s,
  float v,
  float on,
  float off,
  uint32_t onMs,
  uint32_t offMs,
  uint32_t now
) {
  if (!s.active) {
    if (v >= on) {
      if (!s.pending) {
        s.pending = true;
        s.since = now;
      }
      if ((uint32_t)(now - s.since) >= onMs) {
        s.active = true;
        s.pending = false;
      }
    } else {
      s.pending = false;
    }
  } else {
    if (v <= off) {
      if (!s.pending) {
        s.pending = true;
        s.since = now;
      }
      if ((uint32_t)(now - s.since) >= offMs) {
        s.active = false;
        s.pending = false;
      }
    } else {
      s.pending = false;
    }
  }
}

// ---------------- Dual-IMU calibrated sensor readings ----------------
bool selectMuxChannel(uint8_t channel) {
  if (channel >= 8) return false;
  Wire.beginTransmission(MUX_ADDRESS);
  Wire.write(1 << channel);
  return Wire.endTransmission() == 0;
}

float vectorMagnitude(Vector3 v) {
  return sqrtf(v.x*v.x + v.y*v.y + v.z*v.z);
}

bool readOneIMU(uint8_t index, ImuReading &r) {
  if (index >= IMU_COUNT || !selectMuxChannel(index)) return false;
  sensors_event_t a, g, t;
  if (!imus[index]->getEvent(&a, &g, &t)) return false;

  r.accel.x = (a.acceleration.x - accelBias[index][0]) * accelScale[index][0];
  r.accel.y = (a.acceleration.y - accelBias[index][1]) * accelScale[index][1];
  r.accel.z = (a.acceleration.z - accelBias[index][2]) * accelScale[index][2];
  r.gyro.x = g.gyro.x;
  r.gyro.y = g.gyro.y;
  r.gyro.z = g.gyro.z;
  return true;
}

// Signed gravity tilt about each board's local Y axis; zero referenced to
// its own initial accelerometer vector. Requires nondegenerate XZ projection.
float accelHingeAngle(Vector3 initial, Vector3 current) {
  float numerator = initial.x*current.z - initial.z*current.x;
  float denominator = initial.x*current.x + initial.z*current.z;
  return atan2f(numerator, denominator) * RAD_TO_DEG;
}

bool zeroDualIMU() {
  // Called while the brace/book is in the intended NEUTRAL position, still.
  Vector3 sums[IMU_COUNT] = {};
  for (uint16_t n = 0; n < ZERO_SAMPLES; n++) {
    for (uint8_t i = 0; i < IMU_COUNT; i++) {
      ImuReading r;
      if (!readOneIMU(i, r)) return false;
      sums[i].x += r.accel.x;
      sums[i].y += r.accel.y;
      sums[i].z += r.accel.z;
    }
    delay(10);
  }
  for (uint8_t i = 0; i < IMU_COUNT; i++) {
    zeroAccel[i] = {
      sums[i].x/ZERO_SAMPLES,
      sums[i].y/ZERO_SAMPLES,
      sums[i].z/ZERO_SAMPLES
    };
    float xz = sqrtf(zeroAccel[i].x*zeroAccel[i].x +
                     zeroAccel[i].z*zeroAccel[i].z);
    if (!isfinite(xz) || xz < 3.0f) {
      Serial.println("IMU: Insufficient XZ gravity projection for Y tracking");
      return false;
    }
    angleAccel[i] = 0;
    angleFused[i] = 0;
  }
  restAccelMagnitude = vectorMagnitude(zeroAccel[1]);
  if (!isfinite(restAccelMagnitude) || restAccelMagnitude < 1.0f)
    return false;

  angleDeg = 0;
  gyroRadS = 0;
  accelDev = 0;
  angleState = LimitState();
  gyroState = LimitState();
  accelState = LimitState();
  angleFlag = false;
  gyroFlag = false;
  accelFlag = false;
  lastImuUs = micros();
  Serial.println("IMU: NEUTRAL SET (relative angle = 0)");
  return true;
}

bool calibrateDualIMU() {
  Serial.println("IMU: Keep BOTH sensors STATIONARY for gyro calibration");
  delay(1000);
  Vector3 sums[IMU_COUNT] = {};
  Vector3 initialAccel[IMU_COUNT] = {};
  for (uint16_t n = 0; n < GYRO_CAL_SAMPLES; n++) {
    for (uint8_t i = 0; i < IMU_COUNT; i++) {
      ImuReading r;
      if (!readOneIMU(i, r)) return false;
      if (n == 0) initialAccel[i] = r.accel;
      Vector3 change = {r.accel.x-initialAccel[i].x,
                        r.accel.y-initialAccel[i].y,
                        r.accel.z-initialAccel[i].z};
      if (vectorMagnitude(change) > 0.8f || vectorMagnitude(r.gyro) > 0.12f) {
        Serial.println("IMU: Motion detected during gyro calibration");
        return false;
      }
      sums[i].x += r.gyro.x;
      sums[i].y += r.gyro.y;
      sums[i].z += r.gyro.z;
    }
    delay(10);
  }
  for (uint8_t i = 0; i < IMU_COUNT; i++) {
    gyroBias[i] = {sums[i].x/GYRO_CAL_SAMPLES,
                   sums[i].y/GYRO_CAL_SAMPLES,
                   sums[i].z/GYRO_CAL_SAMPLES};
  }
  Serial.println("IMU: Gyroscope calibration complete");
  if (!zeroDualIMU()) return false;
  return true;
}

void readIMU() {
  ImuReading r[IMU_COUNT];
  uint32_t sampleStarted = micros();
  float dt = (uint32_t)(sampleStarted - lastImuUs) / 1000000.0f;
  lastImuUs = sampleStarted;
  if (dt <= 0.0f || dt > 0.2f) return;

  if (!readOneIMU(0, r[0]) || !readOneIMU(1, r[1])) {
    Serial.println("IMU: read failed; IMU data marked unavailable");
    imuAvailable = false;
    angleFlag = gyroFlag = accelFlag = false;
    return;
  }
  const float alpha = expf(-dt / FILTER_TAU_S);
  float correctedOmegaY[IMU_COUNT];
  for (uint8_t i = 0; i < IMU_COUNT; i++) {
    angleAccel[i] = accelHingeAngle(zeroAccel[i], r[i].accel);
    correctedOmegaY[i] = r[i].gyro.y - gyroBias[i].y;
    float gyroStepDeg = correctedOmegaY[i] * RAD_TO_DEG * dt;
    angleFused[i] = alpha * (angleFused[i] + gyroStepDeg) +
                    (1.0f - alpha) * angleAccel[i];
  }

  // Both MPU6050 Y axes previously tested to rotate in the same direction.
  // This is a planar/hinge motion estimate, NOT an arbitrary 3D shoulder angle.
  float relativeSignedDeg = -(angleFused[1] - angleFused[0]);
  angleDeg = constrain(fabsf(relativeSignedDeg), 0.0f, 180.0f);
  gyroRadS = fabsf(correctedOmegaY[1] - correctedOmegaY[0]);
  accelDev = fabsf(vectorMagnitude(r[1].accel) - restAccelMagnitude);

  if (!isfinite(angleDeg) || !isfinite(gyroRadS) || !isfinite(accelDev)) {
    imuAvailable = false;
    angleFlag = gyroFlag = accelFlag = false;
    return;
  }

  uint32_t now = millis();
  updateLimit(angleState, angleDeg, ANGLE_ON, ANGLE_OFF, 200, 200, now);
  updateLimit(gyroState, gyroRadS, GYRO_ON, GYRO_OFF, 60, 150, now);
  updateLimit(accelState, accelDev, ACCEL_ON, ACCEL_OFF, 60, 150, now);
  angleFlag = angleState.active;
  gyroFlag = gyroState.active;
  accelFlag = accelState.active;
  imuSamples++;
}

// Optional manual re-zero when sender USB Serial Monitor is connected.
// Must be done stationary in neutral; blocks sampling during calibration.
void serviceSensorSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'z' || c == 'Z') {
      Serial.println("IMU: Re-zero requested; keep sensors still in neutral");
      bool success = zeroDualIMU();
      if (!success) {
        imuAvailable = false;
        Serial.println("IMU: Re-zero FAILED; restart with sensors stationary");
      }
    }
  }
}

// Receive threshold updates from receiver
void receiveThresholdUpdate() {
  if (!thresholdChar.written()) return;

  if (thresholdChar.valueLength() != 13) {
    Serial.println("THRESHOLD_ERROR: Invalid packet length");
    return;
  }

  uint8_t packet[13];

  if (thresholdChar.readValue(packet, 13) != 13) return;

  uint8_t sequence = packet[0];

  uint16_t angleOnRaw, angleOffRaw;
  uint16_t gyroOnRaw, gyroOffRaw;
  uint16_t accelOnRaw, accelOffRaw;

  memcpy(&angleOnRaw, packet + 1, 2);
  memcpy(&angleOffRaw, packet + 3, 2);
  memcpy(&gyroOnRaw, packet + 5, 2);
  memcpy(&gyroOffRaw, packet + 7, 2);
  memcpy(&accelOnRaw, packet + 9, 2);
  memcpy(&accelOffRaw, packet + 11, 2);

  float newAngleOn = angleOnRaw / 10.0f;
  float newAngleOff = angleOffRaw / 10.0f;
  float newGyroOn = gyroOnRaw / 1000.0f;
  float newGyroOff = gyroOffRaw / 1000.0f;
  float newAccelOn = accelOnRaw / 1000.0f;
  float newAccelOff = accelOffRaw / 1000.0f;

  if (
    newAngleOn <= newAngleOff ||
    newGyroOn <= newGyroOff ||
    newAccelOn <= newAccelOff ||
    newAngleOn > 180.0f ||
    newGyroOn > 65.0f ||
    newAccelOn > 65.0f
  ) {
    Serial.println("THRESHOLD_ERROR: Invalid values");
    return;
  }

  ANGLE_ON = newAngleOn;
  ANGLE_OFF = newAngleOff;
  GYRO_ON = newGyroOn;
  GYRO_OFF = newGyroOff;
  ACCEL_ON = newAccelOn;
  ACCEL_OFF = newAccelOff;

  angleState.pending = false;
  gyroState.pending = false;
  accelState.pending = false;

  thresholdAckChar.writeValue(&sequence, 1);

  Serial.print("THRESHOLDS_APPLIED,");
  Serial.println(sequence);
}

void sampleThermistor() {
  int adc = analogRead(thermPin);

  if (adc <= 0 || adc >= 4095) {
    tempC = NAN;
    return;
  }

  float resistance = FIXED_R * adc / (4095.0f - adc);

  float kelvin = 1.0f / (
    1.0f / (T25_C + 273.15f) +
    logf(resistance / R25) / BETA
  );

  float measured = kelvin - 273.15f;
  tempC = 1.0127f * measured + 0.5597f;

  if (!isfinite(tempC)) tempC = NAN;

  if (BLE.connected()) {
    tempChar.writeValue((const uint8_t*)&tempC, 4);
  }
}

void sendEMG() {
  if (!BLE.connected()) return;

  emgVoltage =
    ((float)emgSumADC / EMG_SAMPLES_PER_PACKET) * ADC_SCALE;

  emgChar.writeValue(
    (const uint8_t*)&emgVoltage,
    sizeof(emgVoltage)
  );

  emgPacketsSent++;
}

void sendIMU() {
  if (!BLE.connected()) return;

  uint8_t packet[16] = {0};

  memcpy(packet, &angleDeg, 4);
  memcpy(packet + 4, &gyroRadS, 4);
  memcpy(packet + 8, &accelDev, 4);

  packet[12] =
    (angleFlag ? 1 : 0) |
    (gyroFlag ? 2 : 0) |
    (accelFlag ? 4 : 0);

  packet[13] = imuAvailable ? 1 : 0;
  packet[14] = (uint8_t)(imuSequence & 0xFF);
  packet[15] = (uint8_t)(imuSequence >> 8);

  imuSequence++;

  imuChar.writeValue(packet, sizeof(packet));
}

void setup() {
  Serial.begin(115200);

  uint32_t started = millis();
  while (!Serial && (uint32_t)(millis() - started) < 2500) {
    delay(10);
  }

  Serial.println("SMARTCUFF SENDER");

  analogReadResolution(12);

  Serial.println("Initializing dual MPU6050 IMUs through PCA9548A...");
  Wire.begin();
  Wire.setClock(100000);  // Matches tested dual-IMU wiring; evaluate 400k later.
  bool allFound = true;
  for (uint8_t i = 0; i < IMU_COUNT; i++) {
    if (!selectMuxChannel(i) || !imus[i]->begin(0x68, &Wire)) {
      Serial.print("IMU: Missing MPU6050 on mux channel ");
      Serial.println(i);
      allFound = false;
      break;
    }
    imus[i]->setAccelerometerRange(MPU6050_RANGE_8_G);
    imus[i]->setGyroRange(MPU6050_RANGE_500_DEG);
    imus[i]->setFilterBandwidth(MPU6050_BAND_21_HZ);
  }
  imuAvailable = allFound && calibrateDualIMU();
  if (!imuAvailable) {
    Serial.println("IMU: NOT READY. EMG/temp/BLE will continue; restart with both stationary.");
  }

  if (!BLE.begin()) {
    Serial.println("ERROR: BLE.begin failed");
    while (true) delay(100);
  }

  BLE.setLocalName("MKR-SENDER");
  BLE.setAdvertisedService(dataService);

  dataService.addCharacteristic(emgChar);
  dataService.addCharacteristic(tempChar);
  dataService.addCharacteristic(imuChar);
  dataService.addCharacteristic(thresholdChar);
  dataService.addCharacteristic(thresholdAckChar);

  BLE.addService(dataService);

  float zeroEMG = 0.0f;
  emgChar.writeValue((const uint8_t*)&zeroEMG, 4);

  uint8_t initialAck = 0;
  thresholdAckChar.writeValue(&initialAck, 1);

  sampleThermistor();
  tempChar.writeValue((const uint8_t*)&tempC, 4);

  BLE.advertise();

  Serial.println("BLE: Advertising as MKR-SENDER");

  nextEmgUs = micros();
  lastImuUs = micros();
  lastImuSendMs = millis();
  lastTempMs = millis();
}

void loop() {
  uint32_t nowUs = micros();

  if ((int32_t)(nowUs - nextEmgUs) >= 0) {
    uint32_t late = (uint32_t)(nowUs - nextEmgUs);

    if (late >= EMG_PERIOD_US) {
      uint32_t missed = late / EMG_PERIOD_US;
      emgMissed += missed;
      nextEmgUs += missed * EMG_PERIOD_US;
    }

    nextEmgUs += EMG_PERIOD_US;

    uint16_t sample = analogRead(A0);
    emgSumADC += sample;
    emgSampleCount++;
    emgSamples++;

    if (emgSampleCount >= EMG_SAMPLES_PER_PACKET) {
      sendEMG();
      emgSumADC = 0;
      emgSampleCount = 0;
    }
  }

  if (
    imuAvailable &&
    (uint32_t)(micros() - lastImuUs) >= 20000
  ) {
    uint32_t late = (uint32_t)(micros() - lastImuUs);

    if (late >= 40000) {
      imuMissed += (late / 20000) - 1;
    }

    // readIMU() calculates dt and updates lastImuUs itself.
    // Do not update lastImuUs here or dt becomes nearly zero.
    readIMU();
  }

  uint32_t nowMs = millis();

  if ((uint32_t)(nowMs - lastTempMs) >= TEMP_PERIOD_MS) {
    lastTempMs = nowMs;
    sampleThermistor();
  }

  if ((uint32_t)(nowMs - lastImuSendMs) >= 50) {
    lastImuSendMs = nowMs;
    sendIMU();
  }

  BLE.poll();
  receiveThresholdUpdate();
  serviceSensorSerial();

  static uint32_t lastDiag = 0;

  if ((uint32_t)(nowMs - lastDiag) >= 5000) {
    lastDiag = nowMs;

    Serial.print("SENDER /5s: EMG samples=");
    Serial.print(emgSamples);
    Serial.print(" missed=");
    Serial.print(emgMissed);
    Serial.print(" packets sent=");
    Serial.print(emgPacketsSent);
    Serial.print(" IMU=");
    Serial.print(imuSamples);
    Serial.print(" ANGLE=");
    if (imuAvailable) Serial.print(angleDeg, 1);
    else Serial.print("NA");
    Serial.print(" missed=");
    Serial.print(imuMissed);
    Serial.print(" TEMP=");

    if (isfinite(tempC)) {
      Serial.print(tempC, 2);
      Serial.print(" C");
    } else {
      Serial.print("NA");
    }

    Serial.print(" BLE=");
    Serial.println(BLE.connected() ? "CONNECTED" : "ADVERTISING");

    emgSamples = 0;
    emgMissed = 0;
    emgPacketsSent = 0;
    imuSamples = 0;
    imuMissed = 0;
  }
}