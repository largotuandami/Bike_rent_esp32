#define TINY_GSM_MODEM_BG96

#include <Arduino.h>
#include <TinyGSM.h>
#include <ArduinoJson.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <esp_system.h>

class BleLogSerial {
 public:
  void begin(unsigned long) {
    NimBLEDevice::init("TDM2421-Logs");
    bleServer = NimBLEDevice::createServer();
    NimBLEService *service = bleServer->createService(
        "6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
    logCharacteristic = service->createCharacteristic(
        "6E400003-B5A3-F393-E0A9-E50E24DCCA9E",
        NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
    recentLog = "TDM2421 BLE log ready\r\n";
    logCharacteristic->setValue(recentLog.c_str());
    service->start();
    NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
    advertising->setName("TDM2421-Logs");
    advertising->addServiceUUID(service->getUUID());
    advertising->enableScanResponse(true);
    advertising->start();
    bleActive = true;
    bleStartMillis = millis();
  }

  bool isActive() const {
    return bleActive;
  }

  bool hasClient() const {
    return bleActive && bleServer != nullptr && bleServer->getConnectedCount() > 0;
  }

  unsigned long startedAtMillis() const {
    return bleStartMillis;
  }

  void shutdown() {
    if (!bleActive) {
      return;
    }
    bleActive = false;
    logCharacteristic = nullptr;
    bleServer = nullptr;
    recentLog = "";
    ::Serial.println("BLE: Tat Bluetooth de tiet kiem ac quy");
    NimBLEDevice::deinit(true);
  }

  void println(const char *message) {
    ::Serial.println(message);
    if (!bleActive) {
      return;
    }
    append(message);
    append("\r\n");
    publish();
  }

  void println(const String &message) {
    println(message.c_str());
  }

  void println(unsigned long value) {
    println(String(value));
  }

  void print(const char *message) {
    ::Serial.print(message);
    if (!bleActive) {
      return;
    }
    append(message);
    publish();
  }

  void heartbeat() {
    if (!bleActive) {
      return;
    }
    println("BLE alive");
  }

  void print(const String &message) {
    print(message.c_str());
  }

  void print(int value) {
    print(String(value));
  }

  void print(unsigned long value) {
    print(String(value));
  }

 private:
  NimBLEServer *bleServer = nullptr;
  NimBLECharacteristic *logCharacteristic = nullptr;
  String recentLog;
  bool bleActive = false;
  unsigned long bleStartMillis = 0;

  void publish() {
    if (!bleActive || logCharacteristic == nullptr) {
      return;
    }
    logCharacteristic->setValue(recentLog.c_str());
    logCharacteristic->notify();
  }

  void append(const char *message) {
    recentLog += message;
    if (recentLog.length() > 320) {
      recentLog.remove(0, recentLog.length() - 320);
    }
  }
};

BleLogSerial BleSerial;

// --- CẤU HÌNH PHẦN CỨNG ---
#define simSerial Serial0
#define MCU_SIM_TX_PIN 21
#define MCU_SIM_RX_PIN 20
#define MCU_SIM_EN_PIN 2
#define MCU_LED 10
#define MCU_BOOT_BUTTON_PIN 9  // Nút BOOT/USER (SW1): nhấn giữ >50ms khi đang chạy để bật lại BLE 5 phút
#define MODEM_DTR 0

// 1 = Cấp nguồn qua VBAT + GND (3.8-4.2V): giữ GPIO2=LOW, ngủ đêm dùng AT+CFUN=0 + AT+QSCLK=1 + giữ DTR(GPIO0)=HIGH.
// 0 = Cấp nguồn qua VIN/USB (5-12V): điều khiển nguồn Buck SIM onboard bằng GPIO2=HIGH/LOW.
#define TDM2421_POWER_VIA_VBAT 1

#define RELAY_LOCK_PIN    4    // Relay 1: Khóa/nguồn xe trong thời gian thuê
#define RELAY_LIGHT_PIN   5    // Relay 2: Đèn xe
#define RELAY_SPEAKER_PIN 6    // Relay 3: Loa hướng dẫn
#define RELAY_GEOFENCE_PIN 7   // Relay 4: Cảnh báo ngoài vùng an toàn

#define RELAY_ACTIVE      HIGH // Relay kích mức cao
#define RELAY_INACTIVE    LOW

// --- CẤU HÌNH TỰ NHẬN MỌI SIM VIỆT NAM (Viettel, Vina, Mobi, iTel, Wintel, Vietnamobile...) ---
struct ApnProfile {
  const char* apn;
  const char* user;
  const char* pass;
};

const ApnProfile kApnProfiles[] = {
    {"v-internet", "", ""},      // 0: Viettel (45204)
    {"e-connect", "", ""},       // 1: Viettel SIM Data chuyên dụng
    {"m9-itelecom", "", ""},     // 2: iTel (45208 / MVNO hạ tầng VNPT)
    {"m9-wintel", "", ""},       // 3: Wintel / Reddi (45209 / MVNO hạ tầng VNPT)
    {"m3-world", "mms", "mms"},  // 4: VinaPhone (45202) & dự phòng cho iTel/Wintel
    {"m-wap", "mms", "mms"},     // 5: MobiFone / Local (45201)
    {"internet", "", ""},        // 6: Vietnamobile (45205)
    {"", "", ""},                // 7: Tự động nhận APN từ nhà mạng
};
size_t activeApnIndex = 0;
bool apnDetectedForCurrentSim = false;

// --- CẤU HÌNH SERVER ---
const char* server_host = "www.tramsac.asia";
const int   server_port = 443;
const char* server_base_path = "/api/sync/";
const char* gps_base_path = "/api/gps/";
const char* bike_id     = "BIKE_01";

TinyGsm modem(simSerial);
TinyGsmClientSecure client(modem);

unsigned long lastSyncMillis = 0;
unsigned long lastBleHeartbeatMillis = 0;
bool isBikeUnlocked = false;
unsigned long rentalEndTime = 0;
bool secondGuidanceTriggered = false;
volatile bool speakerActive = false;
volatile unsigned long speakerOffMillis = 0;
bool findSirenEnabled = false;
bool geofenceBlocked = false;
bool lightEnabled = false;
bool lockRelayIsActive = false;
bool lightRelayIsActive = false;
bool modemReady = false;
bool gpsAvailable = false;
bool gpsPowered = false;
bool serverWantsGps = false;
bool modemSleepSupported = false;
bool modemSleeping = false;
bool wokeFromDeepSleep = false;
int modemSetupAttempts = 0;
int consecutiveModemFailures = 0;
unsigned long syncIntervalMs = 10000UL;
unsigned long parkedGpsIntervalMs = 0UL;  // 0 = tắt kiểm tra GPS định kỳ khi đang khóa (server cấu hình)
unsigned long bleAutoOffMs = 90000UL;
unsigned long lockedSinceMillis = 0;
unsigned long lastParkedGpsMillis = 0;
bool parkedGpsWindowActive = false;
unsigned long parkedGpsStartMillis = 0;
unsigned long lastModemRetryMillis = 0;
int consecutiveSyncFailures = 0;
int consecutiveServerNotRented = 0;
const unsigned long MODEM_RETRY_INTERVAL_MS = 30000UL;
const unsigned long RELAY_STAGGER_DELAY_MS = 150UL;
const unsigned long BLE_AUTO_OFF_MS = 90000UL;                // Tự tắt BLE sau 90 giây nếu không ai kết nối
const unsigned long BLE_MANUAL_ON_MS = 300000UL;              // Nhấn nút GPIO9 bật lại BLE 5 phút để debug
const unsigned long GPS_IDLE_SHUTOFF_MS = 180000UL;           // Tắt GPS sau 3 phút khi xe đang khóa
const unsigned long PARKED_GPS_WINDOW_MS = 120000UL;          // Mỗi lần kiểm tra đậu bật GPS tối đa 2 phút
const int MAX_SYNC_FAILURES_BEFORE_RECONNECT = 3;
const int MAX_SERVER_NOT_RENTED_BEFORE_LOCK = 3;
const int MAX_MODEM_FAILURES_BEFORE_OFFLINE_SLEEP = 4;
const size_t MAX_HTTP_RESPONSE_BYTES = 4096;

// Bộ nhớ RTC sống qua Deep Sleep (không ghi Flash): nhớ giờ mở cửa để chống đốt pin khi mất sóng ban đêm.
RTC_DATA_ATTR uint32_t rtcSleepUntilEpoch = 0;
RTC_DATA_ATTR uint32_t rtcLastKnownEpoch = 0;
RTC_DATA_ATTR uint32_t rtcPlannedSleepSec = 0;
RTC_DATA_ATTR uint8_t  rtcConsecutiveOfflineWakes = 0;

// --- LƯU PHIÊN THUÊ VÀO NVS (chống mất phiên khi mất nguồn/reset) ---
// rentalEndEpoch: thời điểm hết thuê theo giờ UTC thật (giây), 0 = chưa biết.
// remain: số giây còn lại tại lần checkpoint gần nhất (dự phòng khi chưa có giờ).
Preferences rentalStore;
bool rentalStoreReady = false;
uint32_t rentalEndEpoch = 0;
bool rentalNeedsClockCheck = false;   // Phiên khôi phục sau reset, chờ đối chiếu giờ thật
unsigned long lastRentalSaveMillis = 0;
const unsigned long RENTAL_SAVE_INTERVAL_MS = 60000UL;
const uint32_t MIN_VALID_EPOCH = 1700000000UL;  // Bỏ qua giờ sai (trước 11/2023)
String lastHandledCommandId;
String pendingAckCommandId;

// Đồng hồ UTC lấy từ server HTTPS (JSON server_epoch hoặc header Date).
uint32_t syncedEpoch = 0;
unsigned long syncedEpochMillis = 0;

void triggerRentalWarningIfDue();
void updateLocalRentalState();

bool hasEpoch() {
  return syncedEpoch != 0;
}

uint32_t currentEpoch() {
  return syncedEpoch + (millis() - syncedEpochMillis) / 1000UL;
}

unsigned long rentalRemainingMs() {
  long remaining = static_cast<long>(rentalEndTime - millis());
  return remaining > 0 ? static_cast<unsigned long>(remaining) : 0UL;
}

void saveLastHandledCommandId(const String &cmdId) {
  if (cmdId.length() == 0 || cmdId == lastHandledCommandId) {
    return;
  }
  lastHandledCommandId = cmdId;
  if (rentalStoreReady) {
    rentalStore.putString("cmdid", lastHandledCommandId);
  }
}

void savePendingAckCommandId(const String &cmdId) {
  if (pendingAckCommandId == cmdId) {
    return;
  }
  pendingAckCommandId = cmdId;
  if (rentalStoreReady) {
    rentalStore.putString("pack", pendingAckCommandId);
  }
}

void clearPendingAckCommandId() {
  savePendingAckCommandId("");
}

void saveRentalState() {
  if (!rentalStoreReady) {
    return;
  }
  lastRentalSaveMillis = millis();
  if (!isBikeUnlocked) {
    rentalStore.putBool("active", false);
    return;
  }
  rentalStore.putULong("remain", rentalRemainingMs() / 1000UL);
  rentalStore.putULong("end", rentalEndEpoch);
  rentalStore.putBool("light", lightEnabled);
  rentalStore.putBool("active", true);
}

void clearRentalState() {
  rentalEndEpoch = 0;
  rentalNeedsClockCheck = false;
  saveRentalState();
}

void startSpeaker(unsigned long duration) {
  speakerActive = true;
  speakerOffMillis = millis() + duration;
  digitalWrite(RELAY_SPEAKER_PIN, RELAY_ACTIVE);
}

void relayEffectsTask(void *) {
  for (;;) {
    unsigned long now = millis();
    if (speakerActive &&
        static_cast<long>(now - speakerOffMillis) >= 0) {
      speakerActive = false;
      if (!findSirenEnabled) {
        digitalWrite(RELAY_SPEAKER_PIN, RELAY_INACTIVE);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(speakerActive ? 10 : 200));
  }
}

void setLockRelay(bool active) {
  lockRelayIsActive = active;
  digitalWrite(RELAY_LOCK_PIN, active ? RELAY_ACTIVE : RELAY_INACTIVE);
}

void setLightRelay(bool active) {
  lightRelayIsActive = active;
  digitalWrite(RELAY_LIGHT_PIN, active ? RELAY_ACTIVE : RELAY_INACTIVE);
}

void applyLockedState() {
  speakerActive = false;
  findSirenEnabled = false;
  setLockRelay(false);
  setLightRelay(false);
  digitalWrite(RELAY_SPEAKER_PIN, RELAY_INACTIVE);
}

void applyActiveRelays() {
  if (!isBikeUnlocked) {
    applyLockedState();
    return;
  }
  if (geofenceBlocked) {
    setLockRelay(false);
    setLightRelay(false);
    digitalWrite(RELAY_GEOFENCE_PIN, RELAY_ACTIVE);
    return;
  }
  digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
  bool turningOnLock = !lockRelayIsActive;
  setLockRelay(true);
  if (lightEnabled) {
    bool turningOnLight = !lightRelayIsActive;
    if (turningOnLock && turningOnLight) {
      vTaskDelay(pdMS_TO_TICKS(RELAY_STAGGER_DELAY_MS));
    }
    setLightRelay(true);
  } else {
    setLightRelay(false);
  }
}

void waitWithLocalTasks(unsigned long durationMs) {
  unsigned long deadline = millis() + durationMs;
  while (static_cast<long>(millis() - deadline) < 0) {
    updateLocalRentalState();
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

// Khôi phục phiên thuê đã lưu ngay khi khởi động, TRƯỚC khi chờ modem (~1 phút),
// để khách đang thuê không bị khóa xe khi ESP32 mất nguồn/reset.
void restoreRentalState() {
  if (!rentalStoreReady) {
    return;
  }
  lastHandledCommandId = rentalStore.getString("cmdid", "");
  pendingAckCommandId = rentalStore.getString("pack", "");
  if (!rentalStore.getBool("active", false)) {
    BleSerial.println("NVS: Khong co phien thue dang hoat dong");
    return;
  }
  uint32_t remainSec = rentalStore.getULong("remain", 0);
  rentalEndEpoch = rentalStore.getULong("end", 0);
  if (remainSec == 0) {
    BleSerial.println("NVS: Phien thue da het gio truoc khi mat nguon");
    clearRentalState();
    return;
  }

  // Tạm tính theo số giây còn lại ở checkpoint cuối; sẽ hiệu chỉnh lại theo
  // trạng thái/giờ UTC thật từ server ở lần đồng bộ đầu tiên.
  isBikeUnlocked = true;
  geofenceBlocked = false;
  lightEnabled = rentalStore.getBool("light", true);
  rentalEndTime = millis() + remainSec * 1000UL;
  rentalNeedsClockCheck = true;
  secondGuidanceTriggered = false;
  applyActiveRelays();
  BleSerial.print(">> NVS: KHOI PHUC PHIEN THUE SAU RESET, CON (tam tinh) ");
  BleSerial.print(static_cast<unsigned long>(remainSec));
  BleSerial.println(" s");
}

// Gọi khi nhận được giờ UTC hợp lệ (và chưa có trạng thái server trực tiếp).
void onEpochSynced(uint32_t epoch) {
  if (epoch < MIN_VALID_EPOCH) {
    return;
  }
  syncedEpoch = epoch;
  syncedEpochMillis = millis();
  if (!isBikeUnlocked) {
    rentalNeedsClockCheck = false;
    return;
  }

  if (rentalNeedsClockCheck && rentalEndEpoch != 0) {
    long remainSec = static_cast<long>(rentalEndEpoch - epoch);
    rentalNeedsClockCheck = false;
    if (remainSec <= 0) {
      consecutiveServerNotRented = 0;
      isBikeUnlocked = false;
      geofenceBlocked = false;
      lightEnabled = false;
      secondGuidanceTriggered = false;
      applyLockedState();
      digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
      clearRentalState();
      BleSerial.println(">> DONG BO GIO: PHIEN THUE DA HET TRONG LUC MAT NGUON, KHOA XE");
      return;
    }
    rentalEndTime = millis() + static_cast<unsigned long>(remainSec) * 1000UL;
    if (remainSec > 120) {
      secondGuidanceTriggered = false;
    }
    BleSerial.print(">> DONG BO GIO: PHIEN THUE CON ");
    BleSerial.print(static_cast<unsigned long>(remainSec));
    BleSerial.println(" s");
    saveRentalState();
  } else if (rentalEndEpoch == 0) {
    // Phiên được mở trước khi có giờ thật: chốt mốc hết giờ tuyệt đối ngay.
    rentalEndEpoch = epoch + rentalRemainingMs() / 1000UL;
    rentalNeedsClockCheck = false;
    saveRentalState();
  }
}

int parseHttpStatusCode(const String &response) {
  int lineEnd = response.indexOf("\r\n");
  if (lineEnd < 0) {
    return 0;
  }
  String statusLine = response.substring(0, lineEnd);
  int firstSpace = statusLine.indexOf(' ');
  if (firstSpace < 0) {
    return 0;
  }
  return statusLine.substring(firstSpace + 1).toInt();
}

long daysFromCivil(int year, int month, int day) {
  year -= month <= 2 ? 1 : 0;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const int yoe = year - era * 400;
  const int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<long>(era) * 146097L + doe - 719468L;
}

// Đọc header "Date: Sun, 23 Nov 2026 09:26:57 GMT" và trả về epoch UTC (0 nếu lỗi).
uint32_t parseHttpDate(const String &response) {
  int headerEnd = response.indexOf("\r\n\r\n");
  if (headerEnd < 0) {
    return 0;
  }
  String headers = response.substring(0, headerEnd);
  headers.toLowerCase();
  int pos = headers.indexOf("\r\ndate:");
  if (pos < 0) {
    return 0;
  }
  int valueStart = pos + 7;
  int lineEnd = response.indexOf("\r\n", valueStart);
  if (lineEnd < 0 || lineEnd > headerEnd) {
    lineEnd = headerEnd;
  }
  String value = response.substring(valueStart, lineEnd);
  value.trim();

  int day = 0, year = 0, hour = 0, minute = 0, second = 0;
  char monthName[4] = {0};
  if (sscanf(value.c_str(), "%*3s, %d %3s %d %d:%d:%d",
             &day, monthName, &year, &hour, &minute, &second) != 6) {
    return 0;
  }
  static const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char *found = strstr(months, monthName);
  if (found == nullptr || ((found - months) % 3) != 0) {
    return 0;
  }
  int month = static_cast<int>((found - months) / 3) + 1;
  if (day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) {
    return 0;
  }
  long days = daysFromCivil(year, month, day);
  long long epoch = static_cast<long long>(days) * 86400LL +
                    hour * 3600L + minute * 60L + second;
  if (epoch < MIN_VALID_EPOCH || epoch > 0xFFFFFFFFLL) {
    return 0;
  }
  return static_cast<uint32_t>(epoch);
}

void detectPreferredApnFromSim() {
  String op = modem.getOperator();
  String opLower = op;
  opLower.toLowerCase();

  String imsi = modem.getIMSI();
  imsi.trim();
  String plmn = imsi.length() >= 5 ? imsi.substring(0, 5) : "";

  size_t detected = activeApnIndex;
  bool matched = true;
  if (opLower.indexOf("itel") >= 0) {
    detected = 2;  // m9-itelecom
  } else if (opLower.indexOf("wintel") >= 0 || opLower.indexOf("reddi") >= 0) {
    detected = 3;  // m9-wintel
  } else if (opLower.indexOf("viettel") >= 0) {
    detected = 0;  // v-internet
  } else if (opLower.indexOf("vina") >= 0) {
    detected = 4;  // m3-world
  } else if (opLower.indexOf("mobi") >= 0 || opLower.indexOf("local") >= 0) {
    detected = 5;  // m-wap
  } else if (opLower.indexOf("vietnamobile") >= 0 || opLower.indexOf("vnm") >= 0) {
    detected = 6;  // internet
  } else if (plmn == "45204") {
    detected = 0;  // Viettel
  } else if (plmn == "45208") {
    detected = 2;  // iTel
  } else if (plmn == "45209") {
    detected = 3;  // Wintel
  } else if (plmn == "45202") {
    detected = 4;  // VinaPhone
  } else if (plmn == "45201") {
    detected = 5;  // MobiFone / Local
  } else if (plmn == "45205") {
    detected = 6;  // Vietnamobile
  } else {
    matched = false;
  }

  activeApnIndex = detected;
  apnDetectedForCurrentSim = true;

  BleSerial.print("SIM mang: ");
  BleSerial.print(op.length() > 0 ? op : "(chua ro)");
  BleSerial.print(" | PLMN: ");
  BleSerial.print(plmn.length() > 0 ? plmn : "N/A");
  BleSerial.print(" -> uu tien APN: ");
  BleSerial.println(matched ? kApnProfiles[activeApnIndex].apn : "(tu do)");
}

bool connectMobileData() {
  if (!apnDetectedForCurrentSim) {
    detectPreferredApnFromSim();
  }
  const size_t profileCount = sizeof(kApnProfiles) / sizeof(kApnProfiles[0]);
  for (size_t offset = 0; offset < profileCount; ++offset) {
    size_t idx = (activeApnIndex + offset) % profileCount;
    const ApnProfile& profile = kApnProfiles[idx];

    BleSerial.print("Dang kich hoat Data 4G voi APN: ");
    BleSerial.println(profile.apn[0] ? profile.apn : "(auto)");

    // Cấu hình APN trực tiếp cho EG800K.
    modem.sendAT(String("+CGDCONT=1,\"IP\",\"") + profile.apn + "\"");
    modem.waitResponse();

    if (modem.gprsConnect(profile.apn, profile.user, profile.pass)) {
      activeApnIndex = idx;
      return true;
    }

    BleSerial.println("Loi: Ket noi Data voi APN nay that bai, thu APN du phong...");
    waitWithLocalTasks(2000);
  }
  return false;
}

void wakeModem() {
  digitalWrite(MODEM_DTR, LOW);
  if (modemSleeping) {
    modemSleeping = false;
    vTaskDelay(pdMS_TO_TICKS(60));
  }
}

void sleepModem() {
  if (!modemReady || !modemSleepSupported) {
    return;
  }
  digitalWrite(MODEM_DTR, HIGH);
  modemSleeping = true;
}

void setGpsPower(bool enable) {
  if (!modemReady || enable == gpsPowered) {
    return;
  }
  wakeModem();
  if (enable) {
    String gpsStartResponse;
    modem.sendAT("+QGPS=1");
    int gpsStartStatus = modem.waitResponse(5000L, gpsStartResponse);
    BleSerial.print("GPS bat: ");
    BleSerial.print(gpsStartStatus);
    BleSerial.print(" ");
    BleSerial.println(gpsStartResponse);
    gpsPowered = true;
    gpsAvailable = true;
  } else {
    modem.sendAT("+QGPSEND");
    modem.waitResponse(3000L);
    gpsPowered = false;
    BleSerial.println("GPS: Da tat de tiet kiem ac quy (xe dang khoa)");
  }
}

void updateGpsPowerPolicy() {
  if (!modemReady) {
    return;
  }
  unsigned long now = millis();
  if (isBikeUnlocked || serverWantsGps) {
    parkedGpsWindowActive = false;
    setGpsPower(true);
    return;
  }

  // Giữ GPS bật 3 phút đầu sau khi khởi động/khóa xe để ghi nhận vị trí đậu.
  if (static_cast<long>(now - lockedSinceMillis) < static_cast<long>(GPS_IDLE_SHUTOFF_MS)) {
    setGpsPower(true);
    return;
  }

  // Ban ngày khi xe đậu, chỉ bật GPS kiểm tra định kỳ khi server cấu hình parked_gps_interval > 0.
  if (parkedGpsIntervalMs > 0 && !parkedGpsWindowActive &&
      static_cast<long>(now - lastParkedGpsMillis) >=
          static_cast<long>(parkedGpsIntervalMs)) {
    parkedGpsWindowActive = true;
    parkedGpsStartMillis = now;
    BleSerial.println("GPS: Bat tam thoi kiem tra vi tri xe dau dinh ky");
    setGpsPower(true);
    return;
  }

  if (parkedGpsWindowActive) {
    if (parkedGpsIntervalMs == 0 ||
        static_cast<long>(now - parkedGpsStartMillis) >=
            static_cast<long>(PARKED_GPS_WINDOW_MS)) {
      parkedGpsWindowActive = false;
      lastParkedGpsMillis = now;
      setGpsPower(false);
    }
    return;
  }

  setGpsPower(false);
}

uint32_t estimatedCurrentEpoch() {
  if (hasEpoch()) {
    return currentEpoch();
  }
  if (rtcLastKnownEpoch >= MIN_VALID_EPOCH) {
    return rtcLastKnownEpoch + rtcPlannedSleepSec + (millis() / 1000UL);
  }
  return 0;
}

void enterNightDeepSleep(uint32_t sleepSeconds, uint32_t sleepUntilEpoch = 0) {
  if (sleepSeconds < 60) {
    sleepSeconds = 60;
  }
  if (sleepSeconds > 43200) {
    sleepSeconds = 43200;
  }
  BleSerial.print(">> CHE DO NGU DEM: Dua modem 4G & ESP32 vao Deep Sleep ");
  BleSerial.print(static_cast<unsigned long>(sleepSeconds));
  BleSerial.println(" s");

  rtcSleepUntilEpoch = sleepUntilEpoch;
  rtcLastKnownEpoch = estimatedCurrentEpoch();
  rtcPlannedSleepSec = sleepSeconds;

  applyLockedState();
  digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
  digitalWrite(MCU_LED, LOW);

  wakeModem();
  modem.sendAT("+QGPSEND");
  modem.waitResponse(2000L);
  gpsPowered = false;
  client.stop();

#if TDM2421_POWER_VIA_VBAT
  // Cấp nguồn trực tiếp qua VBAT: không ngắt được nguồn bằng GPIO2 (phải giữ GPIO2=LOW).
  // Tắt sạch RF 4G + SIM (AT+CFUN=0, dự phòng AT+CFUN=4), bật DTR sleep (AT+QSCLK=1)
  // và khóa giữ DTR (GPIO0) = HIGH + toàn bộ chân Relay/LED suốt Deep Sleep để hạ dòng ~0.6-1.5mA.
  modem.gprsDisconnect();
  int cfunStatus = 0;
  for (int attempt = 0; attempt < 2 && cfunStatus != 1; ++attempt) {
    modem.sendAT("+CFUN=0");
    cfunStatus = modem.waitResponse(10000L);
    if (cfunStatus != 1) {
      vTaskDelay(pdMS_TO_TICKS(500));
    }
  }
  if (cfunStatus != 1) {
    BleSerial.println("Canh bao: CFUN=0 loi, thu fallback CFUN=4 (tat RF)");
    modem.sendAT("+CFUN=4");
    cfunStatus = modem.waitResponse(10000L);
  }
  BleSerial.print("Modem tat RF: ");
  BleSerial.println(cfunStatus == 1 ? "OK" : "LOI");
  modem.sendAT("+QSCLK=1");
  modem.waitResponse(2000L);
  simSerial.flush();

  digitalWrite(MCU_SIM_EN_PIN, LOW);
  digitalWrite(MODEM_DTR, HIGH);
  gpio_hold_en(static_cast<gpio_num_t>(MCU_SIM_EN_PIN));
  gpio_hold_en(static_cast<gpio_num_t>(MODEM_DTR));
  gpio_hold_en(static_cast<gpio_num_t>(MCU_LED));
  gpio_hold_en(static_cast<gpio_num_t>(RELAY_LOCK_PIN));
  gpio_hold_en(static_cast<gpio_num_t>(RELAY_LIGHT_PIN));
  gpio_hold_en(static_cast<gpio_num_t>(RELAY_SPEAKER_PIN));
  gpio_hold_en(static_cast<gpio_num_t>(RELAY_GEOFENCE_PIN));
  gpio_deep_sleep_hold_en();
#else
  // Cấp nguồn qua VIN: tắt modem sạch rồi cắt nguồn hoàn toàn Buck SIM qua GPIO2 = LOW.
  modem.sendAT("+QPOWD=1");
  if (modem.waitResponse(1000L) == 1) {
    modem.waitResponse(2500L, GF("POWERED DOWN"));
  }
  simSerial.flush();
  simSerial.end();
  pinMode(MCU_SIM_TX_PIN, INPUT);
  pinMode(MCU_SIM_RX_PIN, INPUT);

  digitalWrite(MODEM_DTR, LOW);
  digitalWrite(MCU_SIM_EN_PIN, LOW);
  gpio_hold_en(static_cast<gpio_num_t>(MCU_SIM_EN_PIN));
  gpio_hold_en(static_cast<gpio_num_t>(MODEM_DTR));
  gpio_hold_en(static_cast<gpio_num_t>(MCU_LED));
  gpio_hold_en(static_cast<gpio_num_t>(RELAY_LOCK_PIN));
  gpio_hold_en(static_cast<gpio_num_t>(RELAY_LIGHT_PIN));
  gpio_hold_en(static_cast<gpio_num_t>(RELAY_SPEAKER_PIN));
  gpio_hold_en(static_cast<gpio_num_t>(RELAY_GEOFENCE_PIN));
  gpio_deep_sleep_hold_en();
#endif

  BleSerial.shutdown();
  Serial.flush();
  delay(100);

  uint64_t sleepUs = static_cast<uint64_t>(sleepSeconds) * 1000000ULL;
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_enable_timer_wakeup(sleepUs);
  esp_deep_sleep_start();
}

void maybeSleepIfOfflineInNightWindow() {
  if (!wokeFromDeepSleep || isBikeUnlocked || speakerActive ||
      findSirenEnabled || BleSerial.hasClient()) {
    return;
  }
  uint32_t estNow = estimatedCurrentEpoch();
  if (estNow < MIN_VALID_EPOCH || rtcSleepUntilEpoch <= estNow + 120UL) {
    return;
  }
  uint32_t remainingNight = rtcSleepUntilEpoch - estNow;
  uint32_t retrySleep = remainingNight > 1800UL ? 1800UL : remainingNight;
  if (rtcConsecutiveOfflineWakes < 255) {
    ++rtcConsecutiveOfflineWakes;
  }
  BleSerial.println(">> MAT SONG TRONG KHUNG NGU DEM: Quay lai Deep Sleep de chong dot ac quy");
  enterNightDeepSleep(retrySleep, rtcSleepUntilEpoch);
}

unsigned long currentModemRetryIntervalMs() {
  if (isBikeUnlocked) {
    return MODEM_RETRY_INTERVAL_MS;  // Đang có khách thuê: thử lại nhanh mỗi 30s
  }
  if (consecutiveModemFailures <= 1) {
    return 30000UL;   // Lần 1: 30 giây
  }
  if (consecutiveModemFailures == 2) {
    return 120000UL;  // Lần 2: 2 phút
  }
  return 300000UL;    // Lần 3: 5 phút (lần 4+ vào Deep Sleep 10–15 phút)
}

void setupModem() {
  modemReady = false;
  gpsAvailable = false;
  gpsPowered = false;
  modemSleepSupported = false;
  modemSleeping = false;
  apnDetectedForCurrentSim = false;
  lastModemRetryMillis = millis();
  ++modemSetupAttempts;
  BleSerial.println("Dang khoi dong Modem Quectel EG800K...");

  pinMode(MODEM_DTR, OUTPUT);
  digitalWrite(MODEM_DTR, LOW);  // Kéo DTR=LOW đánh thức UART của EG800K
  pinMode(MCU_SIM_EN_PIN, OUTPUT);
#if TDM2421_POWER_VIA_VBAT
  // Theo tài liệu TDM2421: cấp nguồn qua VBAT bắt buộc giữ SIM-PWR-EN (GPIO2) mức LOW (0).
  digitalWrite(MCU_SIM_EN_PIN, LOW);
  waitWithLocalTasks((wokeFromDeepSleep && modemSetupAttempts == 1) ? 300 : 4000);
#else
  // GPIO2 là SIM-PWR-EN (set LOW to OFF, giữ HIGH để bật nguồn EG800K).
  digitalWrite(MCU_SIM_EN_PIN, LOW);
  waitWithLocalTasks(1000);
  digitalWrite(MCU_SIM_EN_PIN, HIGH);
  waitWithLocalTasks(5000);
#endif

  BleSerial.println("Dang kiem tra giao tiep voi Modem...");
  const unsigned long baudRates[] = {115200, 9600, 57600, 230400};
  unsigned long detectedBaud = 0;
  for (unsigned long baudRate : baudRates) {
    simSerial.end();
    simSerial.begin(baudRate, SERIAL_8N1, MCU_SIM_RX_PIN, MCU_SIM_TX_PIN);
    waitWithLocalTasks(300);
    while (simSerial.available()) {
      simSerial.read();
    }
    String response;
    for (int attempt = 0; attempt < 3 && response.indexOf("OK") < 0; ++attempt) {
      simSerial.print("AT\r\n");
      unsigned long deadline = millis() + 1000;
      while (static_cast<long>(millis() - deadline) < 0) {
        while (simSerial.available()) {
          response += static_cast<char>(simSerial.read());
        }
        updateLocalRentalState();
        vTaskDelay(pdMS_TO_TICKS(10));
      }
    }
    if (response.indexOf("OK") >= 0) {
      detectedBaud = baudRate;
      BleSerial.print("Da phat hien baud UART: ");
      BleSerial.println(static_cast<unsigned long>(baudRate));
      break;
    }
  }

  if (detectedBaud == 0) {
    BleSerial.println("Loi: Khong nhan duoc phan hoi AT qua UART (kiem tra TX/RX, baud rate, muc logic va modem da bat).");
    return;
  }
  simSerial.begin(detectedBaud, SERIAL_8N1, MCU_SIM_RX_PIN, MCU_SIM_TX_PIN);

#if TDM2421_POWER_VIA_VBAT
  // Nếu thử lại sau khi lỗi mạng nhiều lần, soft-reset modem vì không cắt nguồn bằng GPIO2.
  if (modemSetupAttempts > 1) {
    BleSerial.println("Dang khoi dong lai mem modem (AT+CFUN=1,1)...");
    modem.sendAT("+CFUN=1,1");
    modem.waitResponse(5000L);
    waitWithLocalTasks(5000);
  }
  // Đánh thức lại sóng 4G & SIM sau chế độ ngủ đêm AT+CFUN=0 trước khi gọi modem.init().
  modem.sendAT("+CFUN=1");
  modem.waitResponse(10000L);
  unsigned long simDeadline = millis() + 5000UL;
  while (static_cast<long>(millis() - simDeadline) < 0) {
    if (modem.getSimStatus() == SIM_READY) {
      break;
    }
    waitWithLocalTasks(300);
  }
#endif

  if (!modem.init()) {
    BleSerial.println("Loi: Modem co phan hoi AT nhung khoi tao that bai; kiem tra SIM va trang thai modem.");
    return;
  }
  updateLocalRentalState();

  // Khóa chỉ quét mạng LTE (VN đã tắt 2G và đang tắt 3G) để bám sóng nhanh gấp 2-3 lần;
  // nếu thất bại nhiều lần thì tự mở lại chế độ tự động (0).
  if (modemSetupAttempts < 3) {
    modem.sendAT("+QCFG=\"nwscanmode\",3,1");
  } else {
    modem.sendAT("+QCFG=\"nwscanmode\",0,1");
  }
  modem.waitResponse(2000L);

  BleSerial.println("Dang ket noi nha mang (co the mat 10-30s)...");
  bool networkOk = false;
  for (int attempt = 0; attempt < 6 && !networkOk; ++attempt) {
    networkOk = modem.waitForNetwork(10000L);
    updateLocalRentalState();
  }
  if (!networkOk) {
    BleSerial.println("Loi: Khong tim thay song!");
    return;
  }

  BleSerial.println("Da co song! Dang kich hoat GPRS...");

  if (!connectMobileData()) {
    BleSerial.println("Loi nghiem trong: Van khong the ket noi Data.");
    return;
  }
  updateLocalRentalState();

  // Bật chế độ ngủ qua chân DTR (GPIO0) cho EG800K để tiết kiệm pin giữa các lần đồng bộ.
  modem.sendAT("+QSCLK=1");
  modemSleepSupported = (modem.waitResponse(2000L) == 1);
  BleSerial.print("Modem DTR sleep (QSCLK=1): ");
  BleSerial.println(modemSleepSupported ? "BAT" : "KHONG HO TRO");

  // Yêu cầu mạng LTE bật eDRX chu kỳ ngắn (10.24s) để giảm dòng chờ RF ban ngày nếu trạm BTS hỗ trợ.
  modem.sendAT("+CEDRXS=1,4,\"0001\"");
  int edrxStatus = modem.waitResponse(2000L);
  BleSerial.print("Modem LTE eDRX: ");
  BleSerial.println(edrxStatus == 1 ? "BAT" : "BO QUA");

  modemReady = true;
  gpsAvailable = true;
  modemSetupAttempts = 0;
  consecutiveModemFailures = 0;
  consecutiveSyncFailures = 0;
  // Chỉ bật GPS ngay nếu xe đang thuê; nếu đang khóa thì chờ kết quả sync đầu tiên
  // xác nhận không phải giờ ngủ đêm rồi mới bật GPS để tiết kiệm ắc quy.
  if (isBikeUnlocked) {
    updateGpsPowerPolicy();
  }
  // Tắt đèn LED onboard ESP32 sau khi khởi động xong để tiết kiệm pin.
  digitalWrite(MCU_LED, LOW);
  // Đồng bộ ngay ở vòng lặp đầu tiên sau khi có 4G.
  lastSyncMillis = millis() - syncIntervalMs - 1UL;
  BleSerial.println(">> Da ket noi Internet 4G thanh cong!");
}

long parseContentLength(const String &lowerHeaders) {
  int pos = lowerHeaders.indexOf("\r\ncontent-length:");
  if (pos < 0) {
    return -1;
  }
  int valueStart = pos + 17;
  int lineEnd = lowerHeaders.indexOf("\r\n", valueStart);
  String value = lineEnd >= 0 ? lowerHeaders.substring(valueStart, lineEnd)
                              : lowerHeaders.substring(valueStart);
  value.trim();
  if (value.length() == 0) {
    return -1;
  }
  return value.toInt();
}

bool isChunkedTransfer(const String &lowerHeaders) {
  int pos = lowerHeaders.indexOf("\r\ntransfer-encoding:");
  if (pos < 0) {
    return false;
  }
  int lineEnd = lowerHeaders.indexOf("\r\n", pos + 2);
  String line = lineEnd >= 0 ? lowerHeaders.substring(pos + 2, lineEnd)
                             : lowerHeaders.substring(pos + 2);
  return line.indexOf("chunked") >= 0;
}

String extractHttpBody(const String &response) {
  int headerEnd = response.indexOf("\r\n\r\n");
  if (headerEnd < 0) {
    return "";
  }
  String lowerHeaders = response.substring(0, headerEnd);
  lowerHeaders.toLowerCase();
  String rawBody = response.substring(headerEnd + 4);
  if (!isChunkedTransfer(lowerHeaders)) {
    return rawBody;
  }

  String decoded;
  decoded.reserve(rawBody.length());
  int pos = 0;
  int len = rawBody.length();
  while (pos < len) {
    int lineEnd = rawBody.indexOf("\r\n", pos);
    if (lineEnd < 0) {
      break;
    }
    String sizeStr = rawBody.substring(pos, lineEnd);
    int semi = sizeStr.indexOf(';');
    if (semi >= 0) {
      sizeStr = sizeStr.substring(0, semi);
    }
    sizeStr.trim();
    long chunkSize = strtol(sizeStr.c_str(), nullptr, 16);
    if (chunkSize <= 0) {
      break;
    }
    pos = lineEnd + 2;
    if (pos + chunkSize > len) {
      decoded += rawBody.substring(pos);
      break;
    }
    decoded += rawBody.substring(pos, pos + static_cast<int>(chunkSize));
    pos += static_cast<int>(chunkSize) + 2;
  }
  return decoded;
}

bool readServerResponse(String &response) {
  response = "";
  response.reserve(1024);
  unsigned long deadline = millis() + 15000;
  unsigned long lastDataMillis = millis();
  int headerEnd = -1;
  long contentLength = -1;
  bool chunked = false;
  while (static_cast<long>(millis() - deadline) < 0) {
    bool receivedData = false;
    while (client.available()) {
      int ch = client.read();
      if (ch >= 0 && response.length() < MAX_HTTP_RESPONSE_BYTES) {
        response += static_cast<char>(ch);
      }
      receivedData = true;
    }
    if (receivedData) {
      lastDataMillis = millis();
      if (headerEnd < 0) {
        headerEnd = response.indexOf("\r\n\r\n");
        if (headerEnd >= 0) {
          String lowerHeaders = response.substring(0, headerEnd);
          lowerHeaders.toLowerCase();
          contentLength = parseContentLength(lowerHeaders);
          chunked = isChunkedTransfer(lowerHeaders);
        }
      }
    }
    if (headerEnd >= 0) {
      size_t bodyLen = response.length() - static_cast<size_t>(headerEnd + 4);
      if (contentLength >= 0 && bodyLen >= static_cast<size_t>(contentLength)) {
        break;
      }
      if (chunked &&
          (response.endsWith("\r\n0\r\n\r\n") ||
           (bodyLen == 5 && response.endsWith("0\r\n\r\n")))) {
        break;
      }
      if (!receivedData) {
        unsigned long idleMs = millis() - lastDataMillis;
        // Nếu đã có dữ liệu body thì chờ 500ms yên lặng; nếu mới có header
        // (mạng 4G chậm) thì chờ tối đa 2500ms để không cắt mất JSON UNLOCK.
        if ((bodyLen > 0 && idleMs >= 500) || (bodyLen == 0 && idleMs >= 2500)) {
          break;
        }
      }
    }
    updateLocalRentalState();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  client.stop();
  return headerEnd >= 0;
}

bool parseGpsCoordinate(String token, double &coordinate) {
  token.trim();
  if (token.length() < 2) {
    return false;
  }

  char hemisphere = token.charAt(token.length() - 1);
  token.remove(token.length() - 1);
  double raw = token.toDouble();
  if (raw <= 0.0) {
    return false;
  }

  double degrees = floor(raw / 100.0);
  double minutes = raw - (degrees * 100.0);
  if (minutes < 0.0 || minutes >= 60.0) {
    return false;
  }

  coordinate = degrees + (minutes / 60.0);
  if (hemisphere == 'S' || hemisphere == 'W') {
    coordinate = -coordinate;
  } else if (hemisphere != 'N' && hemisphere != 'E') {
    return false;
  }
  return true;
}

void applyGeofenceState(bool inside) {
  BleSerial.print("Geofence: ");
  BleSerial.println(inside ? "TRONG VUNG" : "NGOAI VUNG");
  if (!inside) {
    geofenceBlocked = true;
    setLockRelay(false);
    setLightRelay(false);
    digitalWrite(RELAY_GEOFENCE_PIN, RELAY_ACTIVE);
    BleSerial.println(">> CANH BAO: XE RA NGOAI VUNG AN TOAN");
  } else {
    geofenceBlocked = false;
    digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
    if (isBikeUnlocked) {
      applyActiveRelays();
    }
  }
}

bool readGpsCoordinates(double &latitude, double &longitude) {
  if (!gpsPowered) {
    return false;
  }
  String gpsResponse;
  modem.sendAT("+QGPSLOC=0");
  int gpsStatus = modem.waitResponse(3000L, gpsResponse);
  int locationStart = gpsResponse.indexOf("+QGPSLOC:");
  if (gpsStatus != 1 && locationStart < 0) {
    return false;
  }
  if (locationStart < 0) {
    return false;
  }
  String location = gpsResponse.substring(locationStart + 9);
  String fields[12];
  int fieldCount = 0;
  int fieldStart = 0;
  while (fieldCount < 12) {
    int comma = location.indexOf(',', fieldStart);
    if (comma < 0) {
      fields[fieldCount++] = location.substring(fieldStart);
      break;
    }
    fields[fieldCount++] = location.substring(fieldStart, comma);
    fieldStart = comma + 1;
  }
  if (fieldCount < 3) {
    return false;
  }

  fields[1].trim();
  fields[2].trim();
  if (!parseGpsCoordinate(fields[1], latitude) ||
      !parseGpsCoordinate(fields[2], longitude)) {
    return false;
  }
  if (latitude == 0.0 && longitude == 0.0) {
    return false;
  }
  return true;
}

bool syncWithServer() {
  wakeModem();

  double gpsLat = 0.0;
  double gpsLon = 0.0;
  bool hasGpsFix = readGpsCoordinates(gpsLat, gpsLon);

  String path = String(server_base_path) + bike_id + "/";
  String query;
  String sentPiggybackAck = pendingAckCommandId;
  if (sentPiggybackAck.length() > 0) {
    query += "ack=" + sentPiggybackAck;
  }
  if (hasGpsFix) {
    if (query.length() > 0) {
      query += "&";
    }
    query += "lat=" + String(gpsLat, 6) + "&lon=" + String(gpsLon, 6);
    BleSerial.print("GPS gop sync: ");
    BleSerial.print(String(gpsLat, 6));
    BleSerial.print(",");
    BleSerial.println(String(gpsLon, 6));
  }
  if (query.length() > 0) {
    path += "?" + query;
  }

  BleSerial.println("Dang dong bo voi server qua HTTPS...");
  if (!client.connect(server_host, server_port)) {
    BleSerial.println("Loi: Khong the ket noi HTTPS toi server");
    String sslState;
    modem.sendAT("+QSSLSTATE=1,0");
    modem.waitResponse(5000L, sslState);
    BleSerial.print("Trang thai SSL: ");
    BleSerial.println(sslState);
    sleepModem();
    return false;
  }

  client.print("GET ");
  client.print(path);
  client.println(" HTTP/1.1");
  client.print("Host: ");
  client.println(server_host);
  client.println("Connection: close");
  client.println();

  String response;
  if (!readServerResponse(response)) {
    BleSerial.println("Loi: Phan hoi server khong hop le");
    sleepModem();
    return false;
  }

  int httpStatus = parseHttpStatusCode(response);
  uint32_t headerEpoch = parseHttpDate(response);
  if (httpStatus != 200) {
    BleSerial.print("Loi: HTTP status tu server khong phai 200: ");
    BleSerial.println(static_cast<unsigned long>(httpStatus));
    if (headerEpoch != 0) {
      onEpochSynced(headerEpoch);
    }
    sleepModem();
    return false;
  }

  if (sentPiggybackAck.length() > 0 && pendingAckCommandId == sentPiggybackAck) {
    clearPendingAckCommandId();
  }

  String body = extractHttpBody(response);
  StaticJsonDocument<1024> doc;
  DeserializationError error = deserializeJson(doc, body);

  if (error) {
    BleSerial.println("Loi phan tich JSON tu server");
    if (headerEpoch != 0) {
      onEpochSynced(headerEpoch);
    }
    sleepModem();
    return false;
  }

  bool hasServerRentalState =
      doc["is_rented"].is<bool>() &&
      (doc["remaining_seconds"].is<int>() || doc["remaining_seconds"].is<long>());
  uint32_t serverEpoch = doc["server_epoch"] | 0UL;
  if (serverEpoch < MIN_VALID_EPOCH) {
    serverEpoch = headerEpoch;
  }
  if (serverEpoch >= MIN_VALID_EPOCH) {
    if (hasServerRentalState) {
      // Có trạng thái trực tiếp từ server nên chỉ cập nhật đồng hồ UTC,
      // tránh khóa tạm 1 nhịp theo rentalEndEpoch cũ trước khi xử lý JSON.
      syncedEpoch = serverEpoch;
      syncedEpochMillis = millis();
    } else {
      onEpochSynced(serverEpoch);
    }
  }

  String cmd = String(doc["command"] | "NONE");
  int serverRemaining = doc["remaining_seconds"] | 0;
  bool serverIsRented = doc["is_rented"] | false;
  bool hasServerLight = doc["light_enabled"].is<bool>();
  bool serverLight = hasServerLight ? doc["light_enabled"].as<bool>() : lightEnabled;
  String commandId = doc["command_id"] | "";
  bool isDuplicateCommand =
      (commandId.length() > 0 && commandId == lastHandledCommandId);

  if (cmd == "UNLOCK") {
    consecutiveServerNotRented = 0;
    int duration = doc["duration"] | 60; // Mặc định mở 60 giây nếu không gửi thời gian
    if (duration <= 0) {
      duration = 60;
    }
    unsigned long now = millis();
    unsigned long extension = static_cast<unsigned long>(duration) * 1000UL;
    bool hasValidLocalSession =
        isBikeUnlocked && static_cast<long>(now - rentalEndTime) < 0;

    if (isDuplicateCommand && serverRemaining <= 0 && !hasValidLocalSession) {
      BleSerial.println(">> LENH HTTPS: UNLOCK TRUNG ID (PHIEN DA KET THUC), BO QUA & GUI ACK");
    } else {
      if (serverRemaining > 0) {
        rentalEndTime = now + static_cast<unsigned long>(serverRemaining) * 1000UL;
      } else if (!isDuplicateCommand) {
        rentalEndTime = hasValidLocalSession
          ? rentalEndTime + extension
          : now + extension;
      }
      isBikeUnlocked = true;
      geofenceBlocked = false;
      rentalNeedsClockCheck = false;
      lightEnabled = hasServerLight ? serverLight : true;
      if (hasEpoch()) {
        rentalEndEpoch = currentEpoch() + rentalRemainingMs() / 1000UL;
      }
      // Lưu NVS trước khi đóng relay để chống mất phiên nếu sập nguồn ngay lúc nhận lệnh.
      saveRentalState();
      if (commandId.length() > 0) {
        saveLastHandledCommandId(commandId);
        savePendingAckCommandId(commandId);
      }
      applyActiveRelays();
      if (!isDuplicateCommand) {
        secondGuidanceTriggered = false;
        if (!speakerActive && !findSirenEnabled) {
          vTaskDelay(pdMS_TO_TICKS(RELAY_STAGGER_DELAY_MS));
        }
        startSpeaker(60000UL);
        BleSerial.println(">> LENH HTTPS: BAT KHOA/DIEN GPIO4, DEN GPIO5, LOA GPIO6 LAN 1");
      } else {
        BleSerial.println(">> LENH HTTPS: UNLOCK TRUNG ID (DA XU LY), DONG BO LAI THOI GIAN & GUI ACK");
      }
    }
  } else if (cmd == "LOCK") {
    consecutiveServerNotRented = 0;
    isBikeUnlocked = false;
    geofenceBlocked = false;
    lightEnabled = false;
    secondGuidanceTriggered = false;
    applyLockedState();
    digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
    clearRentalState();
    BleSerial.println(">> LENH HTTPS: TAT KHOA/DIEN VA DEN");
  } else {
    if (cmd == "LIGHT_ON") {
      lightEnabled = true;
      if (!geofenceBlocked) {
        setLightRelay(true);
      }
      if (isBikeUnlocked) {
        saveRentalState();
      }
      BleSerial.println(">> LENH HTTPS: BAT DEN GPIO5");
    } else if (cmd == "LIGHT_OFF") {
      lightEnabled = false;
      setLightRelay(false);
      if (isBikeUnlocked) {
        saveRentalState();
      }
      BleSerial.println(">> LENH HTTPS: TAT DEN GPIO5");
    } else if (cmd == "FIND") {
      speakerActive = false;
      findSirenEnabled = true;
      digitalWrite(RELAY_SPEAKER_PIN, RELAY_ACTIVE);
      BleSerial.println(">> LENH HTTPS: BAT COI TIM XE GPIO6");
    } else if (cmd == "SILENCE") {
      speakerActive = false;
      findSirenEnabled = false;
      digitalWrite(RELAY_SPEAKER_PIN, RELAY_INACTIVE);
      BleSerial.println(">> LENH HTTPS: TAT COI TIM XE GPIO6");
    }

    // Đối chiếu trạng thái thuê trực tiếp từ server (chỉ khi JSON có đủ trường đúng kiểu).
    if (hasServerRentalState) {
      if (!serverIsRented && serverRemaining <= 0) {
        if (isBikeUnlocked) {
          ++consecutiveServerNotRented;
          BleSerial.print("Canh bao: Server bao is_rented=false (lan ");
          BleSerial.print(consecutiveServerNotRented);
          BleSerial.print("/");
          BleSerial.print(MAX_SERVER_NOT_RENTED_BEFORE_LOCK);
          BleSerial.println(")");
          if (consecutiveServerNotRented >= MAX_SERVER_NOT_RENTED_BEFORE_LOCK) {
            consecutiveServerNotRented = 0;
            isBikeUnlocked = false;
            geofenceBlocked = false;
            lightEnabled = false;
            secondGuidanceTriggered = false;
            applyLockedState();
            digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
            clearRentalState();
            BleSerial.println(">> DONG BO SERVER: HET PHIEN THUE (DA XAC NHAN), KHOA XE");
          }
        } else {
          consecutiveServerNotRented = 0;
        }
      } else if (serverIsRented && serverRemaining > 0) {
        consecutiveServerNotRented = 0;
        bool wasUnlocked = isBikeUnlocked;
        uint32_t oldEndEpoch = rentalEndEpoch;
        bool oldLight = lightEnabled;

        rentalEndTime = millis() + static_cast<unsigned long>(serverRemaining) * 1000UL;
        if (hasEpoch()) {
          rentalEndEpoch = currentEpoch() + static_cast<uint32_t>(serverRemaining);
        }
        if (hasServerLight && cmd != "LIGHT_ON" && cmd != "LIGHT_OFF") {
          lightEnabled = serverLight;
        }
        isBikeUnlocked = true;
        rentalNeedsClockCheck = false;
        if (!wasUnlocked || serverRemaining > 120) {
          secondGuidanceTriggered = false;
        }
        applyActiveRelays();

        long epochDiff = static_cast<long>(rentalEndEpoch - oldEndEpoch);
        bool epochChanged = (rentalEndEpoch != 0 && (oldEndEpoch == 0 || epochDiff > 15 || epochDiff < -15));
        if (!wasUnlocked || lightEnabled != oldLight || epochChanged) {
          saveRentalState();
        }
        if (!wasUnlocked) {
          BleSerial.print(">> DONG BO SERVER: KHOI PHUC PHIEN THUE, CON ");
          BleSerial.print(static_cast<unsigned long>(serverRemaining));
          BleSerial.println(" s");
        }
      } else if (serverRemaining > 0) {
        consecutiveServerNotRented = 0;
        BleSerial.println("Canh bao: Server bao is_rented=false nhung remaining_seconds>0, giu nguyen trang thai");
      }
    }
  }

  if (commandId.length() > 0) {
    saveLastHandledCommandId(commandId);
    savePendingAckCommandId(commandId);
    String ackPath = String(server_base_path) + bike_id + "/?ack=" + commandId;
    client.stop();
    if (client.connect(server_host, server_port)) {
      client.print("GET ");
      client.print(ackPath);
      client.println(" HTTP/1.1");
      client.print("Host: ");
      client.println(server_host);
      client.println("Connection: close");
      client.println();
      String ackResponse;
      if (readServerResponse(ackResponse) && parseHttpStatusCode(ackResponse) == 200) {
        clearPendingAckCommandId();
      }
    }
  }

  // Xử lý kết quả Geofence gộp chung trong /api/sync/ (không cần mở kết nối HTTPS thứ 2).
  if (hasGpsFix && doc["gps_updated"].is<bool>() && doc["gps_updated"].as<bool>() &&
      doc["geofence_inside"].is<bool>()) {
    applyGeofenceState(doc["geofence_inside"].as<bool>());
    if (parkedGpsWindowActive) {
      parkedGpsWindowActive = false;
      lastParkedGpsMillis = millis();
    }
  }

  // Cập nhật chu kỳ đồng bộ và cấu hình GPS từ server Django.
  rtcConsecutiveOfflineWakes = 0;
  if (doc["sync_interval"].is<int>() || doc["sync_interval"].is<long>()) {
    long intervalSec = doc["sync_interval"].as<long>();
    if (intervalSec < 5) intervalSec = 5;
    if (intervalSec > 180) intervalSec = 180;
    syncIntervalMs = static_cast<unsigned long>(intervalSec) * 1000UL;
  }
  if (doc["gps_enabled"].is<bool>()) {
    serverWantsGps = doc["gps_enabled"].as<bool>();
  }
  if (doc["parked_gps_interval"].is<int>() || doc["parked_gps_interval"].is<long>()) {
    long parkedMin = doc["parked_gps_interval"].as<long>();
    if (parkedMin <= 0) {
      parkedGpsIntervalMs = 0UL;
    } else {
      if (parkedMin > 1440) parkedMin = 1440;
      parkedGpsIntervalMs = static_cast<unsigned long>(parkedMin) * 60000UL;
    }
  }

  // Ghi nhận thời điểm chuyển sang trạng thái khóa để tắt GPS sau 3 phút.
  if (!isBikeUnlocked && lockedSinceMillis == 0) {
    lockedSinceMillis = millis();
  } else if (isBikeUnlocked) {
    lockedSinceMillis = 0;
  }

  // Kiểm tra chế độ ngủ đêm (Deep Sleep) do admin cấu hình trên server.
  long requestedSleepSec = 0;
  if (doc["sleep_seconds"].is<int>() || doc["sleep_seconds"].is<long>()) {
    requestedSleepSec = doc["sleep_seconds"].as<long>();
  }
  uint32_t sleepUntilEpoch = doc["sleep_until_epoch"] | 0UL;
  if (requestedSleepSec >= 60 &&
      !isBikeUnlocked &&
      !speakerActive &&
      !findSirenEnabled &&
      cmd == "NONE" &&
      pendingAckCommandId.length() == 0) {
    if (requestedSleepSec > 43200) {
      requestedSleepSec = 43200;
    }
    enterNightDeepSleep(static_cast<uint32_t>(requestedSleepSec), sleepUntilEpoch);
  } else if (requestedSleepSec == 0) {
    rtcSleepUntilEpoch = 0;
  }

  updateGpsPowerPolicy();
  sleepModem();
  return true;
}

void sendGpsUpdate() {
  String gpsResponse;
  modem.sendAT("+QGPSLOC=0");
  int gpsStatus = modem.waitResponse(5000L, gpsResponse);
  int locationStart = gpsResponse.indexOf("+QGPSLOC:");
  if (gpsStatus != 1 && locationStart < 0) {
    BleSerial.print("GPS loc status: ");
    BleSerial.print(gpsStatus);
    BleSerial.print(" ");
    BleSerial.println(gpsResponse);
    BleSerial.println("Loi: GPS chua co fix hoac modem khong phan hoi");
    return;
  }
  BleSerial.print("GPS raw: ");
  BleSerial.println(gpsResponse);
  if (locationStart < 0) {
    BleSerial.println("Loi: QGPSLOC khong co du lieu");
    return;
  }
  String location = gpsResponse.substring(locationStart + 9);
  String fields[12];
  int fieldCount = 0;
  int fieldStart = 0;
  while (fieldCount < 12) {
    int comma = location.indexOf(',', fieldStart);
    if (comma < 0) {
      fields[fieldCount++] = location.substring(fieldStart);
      break;
    }
    fields[fieldCount++] = location.substring(fieldStart, comma);
    fieldStart = comma + 1;
  }
  if (fieldCount < 3) {
    BleSerial.println("Loi: QGPSLOC thieu truong toa do");
    return;
  }

  fields[0].trim();
  fields[1].trim();
  fields[2].trim();

  double latitude = 0.0;
  double longitude = 0.0;
  if (!parseGpsCoordinate(fields[1], latitude) ||
      !parseGpsCoordinate(fields[2], longitude)) {
    BleSerial.println("Loi: Khong the phan tich toa do GPS");
    return;
  }
  if (latitude == 0.0 && longitude == 0.0) {
    return;
  }

  String path = String(gps_base_path) + bike_id + "/";
  if (!client.connect(server_host, server_port)) {
    BleSerial.println("Loi: Khong the gui GPS toi server");
    return;
  }

  StaticJsonDocument<160> request;
  request["latitude"] = latitude;
  request["longitude"] = longitude;
  String body;
  serializeJson(request, body);
  BleSerial.print("GPS: ");
  BleSerial.print(String(latitude, 6));
  BleSerial.print(",");
  BleSerial.println(String(longitude, 6));
  client.print("POST ");
  client.print(path);
  client.println(" HTTP/1.1");
  client.print("Host: ");
  client.println(server_host);
  client.println("Content-Type: application/json");
  client.print("Content-Length: ");
  client.println(body.length());
  client.println("Connection: close");
  client.println();
  client.print(body);

  String response;
  if (!readServerResponse(response)) {
    BleSerial.println("Loi: Server khong tra ve phan hoi GPS");
    return;
  }
  uint32_t gpsHeaderEpoch = parseHttpDate(response);
  if (gpsHeaderEpoch != 0) {
    onEpochSynced(gpsHeaderEpoch);
  }
  if (parseHttpStatusCode(response) != 200) {
    BleSerial.println("Loi: API GPS tra ve HTTP khac 200");
    return;
  }
  StaticJsonDocument<256> result;
  String responseBody = extractHttpBody(response);
  if (deserializeJson(result, responseBody)) {
    BleSerial.println("Loi: Phan tich phan hoi GPS that bai");
    return;
  }
  if (!result.containsKey("inside_geofence")) {
    BleSerial.print("Loi: API GPS khong co inside_geofence: ");
    BleSerial.println(responseBody);
    return;
  }
  bool inside = result["inside_geofence"].as<bool>();
  BleSerial.print("Geofence: ");
  BleSerial.println(inside ? "TRONG VUNG" : "NGOAI VUNG");
  if (!inside) {
    geofenceBlocked = true;
    setLockRelay(false);
    setLightRelay(false);
    digitalWrite(RELAY_GEOFENCE_PIN, RELAY_ACTIVE);
    BleSerial.println(">> CANH BAO: XE RA NGOAI VUNG AN TOAN");
  } else {
    geofenceBlocked = false;
    digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
    if (isBikeUnlocked) {
      applyActiveRelays();
    }
  }
}

void setup() {
  // Nhả khóa giữ mức GPIO sau khi thức dậy từ Deep Sleep ban đêm.
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis(static_cast<gpio_num_t>(MCU_SIM_EN_PIN));
  gpio_hold_dis(static_cast<gpio_num_t>(MODEM_DTR));
  gpio_hold_dis(static_cast<gpio_num_t>(MCU_LED));
  gpio_hold_dis(static_cast<gpio_num_t>(RELAY_LOCK_PIN));
  gpio_hold_dis(static_cast<gpio_num_t>(RELAY_LIGHT_PIN));
  gpio_hold_dis(static_cast<gpio_num_t>(RELAY_SPEAKER_PIN));
  gpio_hold_dis(static_cast<gpio_num_t>(RELAY_GEOFENCE_PIN));
  // Hạ xung CPU xuống 80MHz (APB vẫn giữ 80MHz, UART0/BLE/USB hoạt động bình thường).
  setCpuFrequencyMhz(80);

  esp_reset_reason_t resetReason = esp_reset_reason();
  wokeFromDeepSleep = (resetReason == ESP_RST_DEEPSLEEP);

  Serial.begin(115200);
  // Khi thức dậy kiểm tra định kỳ trong đêm từ Deep Sleep thì không bật BLE để tiết kiệm pin tối đa.
  if (!wokeFromDeepSleep) {
    bleAutoOffMs = BLE_AUTO_OFF_MS;
    BleSerial.begin(115200);
  }
  delay(10);

  // Khởi tạo trạng thái Relay, nút USER/GPIO9 và SIM-PWR-EN ngay lập tức.
  pinMode(MCU_BOOT_BUTTON_PIN, INPUT_PULLUP);
  pinMode(MCU_SIM_EN_PIN, OUTPUT);
#if TDM2421_POWER_VIA_VBAT
  digitalWrite(MCU_SIM_EN_PIN, LOW);
#endif
  pinMode(MCU_LED, OUTPUT);
  pinMode(RELAY_LOCK_PIN, OUTPUT);
  pinMode(RELAY_LIGHT_PIN, OUTPUT);
  pinMode(RELAY_SPEAKER_PIN, OUTPUT);
  pinMode(RELAY_GEOFENCE_PIN, OUTPUT);
  digitalWrite(MCU_LED, wokeFromDeepSleep ? LOW : HIGH);
  setLockRelay(false);
  setLightRelay(false);
  digitalWrite(RELAY_SPEAKER_PIN, RELAY_INACTIVE);
  digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
  BaseType_t taskCreated = xTaskCreate(
      relayEffectsTask, "relay-effects", 4096, nullptr, 2,
      nullptr);
  if (taskCreated != pdPASS) {
    BleSerial.println("Loi: Khong tao duoc task dieu khien relay GPIO5/GPIO6");
  }

  BleSerial.print("Ly do reset: ");
  BleSerial.println(static_cast<unsigned long>(resetReason));

  // Khôi phục phiên thuê đã lưu trước khi chờ modem.
  rentalStoreReady = rentalStore.begin("rental", false);
  if (!rentalStoreReady) {
    BleSerial.println("Loi: Khong mo duoc NVS 'rental'; phien thue se khong duoc luu");
  }
  restoreRentalState();
  if (!isBikeUnlocked) {
    // Nếu thức dậy từ Deep Sleep ban đêm thì không bật cửa sổ GPS 3 phút để kiểm tra nhanh rồi ngủ tiếp.
    lockedSinceMillis = wokeFromDeepSleep ? (millis() - GPS_IDLE_SHUTOFF_MS) : millis();
    lastParkedGpsMillis = millis();
  }

  // Kết nối 4G để gọi API HTTPS
  setupModem();
  if (!modemReady) {
    consecutiveModemFailures = 1;
    maybeSleepIfOfflineInNightWindow();
  }
}

void triggerRentalWarningIfDue() {
  if (!isBikeUnlocked || secondGuidanceTriggered) {
    return;
  }

  long remaining = static_cast<long>(rentalEndTime - millis());
  if (remaining <= 120000 && remaining > 0) {
    secondGuidanceTriggered = true;
    startSpeaker(static_cast<unsigned long>(remaining));
    BleSerial.println(">> HUONG DAN: CON 2 PHUT, BAT LOA GPIO6 LAN 2");
  }
}

void updateLocalRentalState() {
  // Tự động khóa xe khi hết thời gian thuê
  if (isBikeUnlocked && static_cast<long>(millis() - rentalEndTime) >= 0) {
    consecutiveServerNotRented = 0;
    isBikeUnlocked = false;
    geofenceBlocked = false;
    lightEnabled = false;
    secondGuidanceTriggered = false;
    lockedSinceMillis = millis();
    applyLockedState();
    digitalWrite(RELAY_GEOFENCE_PIN, RELAY_INACTIVE);
    clearRentalState();
    BleSerial.println(">> DA HET GIO THUE: TU DONG KHOA XE");
  }
  triggerRentalWarningIfDue();

  // Checkpoint số giây còn lại vào NVS định kỳ trong lúc đang thuê.
  if (isBikeUnlocked &&
      static_cast<long>(millis() - lastRentalSaveMillis) >=
          static_cast<long>(RENTAL_SAVE_INTERVAL_MS)) {
    saveRentalState();
  }
}

void handleBootButtonBleToggle() {
  if (BleSerial.isActive() || digitalRead(MCU_BOOT_BUTTON_PIN) != LOW) {
    return;
  }
  vTaskDelay(pdMS_TO_TICKS(50));
  if (digitalRead(MCU_BOOT_BUTTON_PIN) == LOW) {
    bleAutoOffMs = BLE_MANUAL_ON_MS;
    BleSerial.begin(115200);
    digitalWrite(MCU_LED, HIGH);
    vTaskDelay(pdMS_TO_TICKS(200));
    digitalWrite(MCU_LED, LOW);
    BleSerial.println("BLE: Da bat lai bang nut USER/GPIO9 (5 phut)");
  }
}

void maybeEnterIdleLightSleep() {
  // Chỉ vào Light Sleep sau khi BLE đã tắt, loa không kêu và modem đang sẵn sàng.
  // Giữ cổng USB CDC và BLE 100% ổn định trong giai đoạn debug/nạp code.
  if (BleSerial.isActive() || speakerActive || !modemReady) {
    return;
  }

  unsigned long now = millis();
  long untilSync = static_cast<long>((lastSyncMillis + syncIntervalMs) - now);
  if (untilSync < 1000L) {
    return;
  }

  unsigned long sleepMs = static_cast<unsigned long>(untilSync);
  if (isBikeUnlocked) {
    unsigned long remainRental = rentalRemainingMs();
    if (remainRental < 1000UL) {
      return;
    }
    if (remainRental < sleepMs) {
      sleepMs = remainRental;
    }
    if (!secondGuidanceTriggered && remainRental > 120000UL) {
      unsigned long untilWarn = remainRental - 120000UL;
      if (untilWarn < 1000UL) {
        return;
      }
      if (untilWarn < sleepMs) {
        sleepMs = untilWarn;
      }
    }
    long untilSave = static_cast<long>((lastRentalSaveMillis + RENTAL_SAVE_INTERVAL_MS) - now);
    if (untilSave > 0 && static_cast<unsigned long>(untilSave) < sleepMs) {
      sleepMs = static_cast<unsigned long>(untilSave);
    }
  }

  if (sleepMs < 1000UL) {
    return;
  }
  unsigned long maxChunkMs = isBikeUnlocked ? 15000UL : 60000UL;
  if (sleepMs > maxChunkMs) {
    sleepMs = maxChunkMs;
  }

  // Đảm bảo modem đã kéo DTR=HIGH trước khi ESP32 vào Light Sleep (giữ nguyên trạng thái mọi relay).
  sleepModem();
  Serial.flush();
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(sleepMs) * 1000ULL);
  bool gpioWakeArmed = (digitalRead(MCU_BOOT_BUTTON_PIN) == HIGH);
  if (gpioWakeArmed) {
    gpio_wakeup_enable(static_cast<gpio_num_t>(MCU_BOOT_BUTTON_PIN), GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
  }
  esp_light_sleep_start();
  if (gpioWakeArmed) {
    gpio_wakeup_disable(static_cast<gpio_num_t>(MCU_BOOT_BUTTON_PIN));
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
  }
}

void loop() {
  handleBootButtonBleToggle();

  if (BleSerial.isActive()) {
    if (static_cast<long>(millis() - lastBleHeartbeatMillis) >= 5000) {
      lastBleHeartbeatMillis = millis();
      BleSerial.heartbeat();
    }
    if (!BleSerial.hasClient() &&
        static_cast<long>(millis() - BleSerial.startedAtMillis()) >=
            static_cast<long>(bleAutoOffMs)) {
      BleSerial.shutdown();
    }
  }

  updateLocalRentalState();

  // Tự động thử kết nối lại modem theo Exponential Backoff để tránh đốt cạn ắc quy khi mất sóng kéo dài
  if (!modemReady) {
    if (static_cast<long>(millis() - lastModemRetryMillis) >=
        static_cast<long>(currentModemRetryIntervalMs())) {
      BleSerial.println("Modem chua san sang: thu ket noi lai 4G...");
      setupModem();
      if (!modemReady) {
        ++consecutiveModemFailures;
        maybeSleepIfOfflineInNightWindow();
        if (!isBikeUnlocked && !speakerActive && !findSirenEnabled &&
            !BleSerial.hasClient() &&
            consecutiveModemFailures >= MAX_MODEM_FAILURES_BEFORE_OFFLINE_SLEEP) {
          if (rtcConsecutiveOfflineWakes < 255) {
            ++rtcConsecutiveOfflineWakes;
          }
          uint32_t offlineSleepSec = rtcConsecutiveOfflineWakes >= 3 ? 900UL : 600UL;
          BleSerial.println(">> MAT SONG 4G KEO DAI: Dua modem ve CFUN=0 & Deep Sleep tam thoi");
          enterNightDeepSleep(offlineSleepSec, rtcSleepUntilEpoch);
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
    return;
  }

  // Đồng bộ lệnh + GPS gộp chung trong 1 kết nối HTTPS theo chu kỳ server quy định
  if (static_cast<long>(millis() - lastSyncMillis) >= static_cast<long>(syncIntervalMs)) {
    lastSyncMillis = millis();
    if (syncWithServer()) {
      consecutiveSyncFailures = 0;
    } else {
      ++consecutiveSyncFailures;
      if (consecutiveSyncFailures == 1) {
        maybeSleepIfOfflineInNightWindow();
      }
      if (consecutiveSyncFailures >= MAX_SYNC_FAILURES_BEFORE_RECONNECT) {
        BleSerial.println("Canh bao: Dong bo HTTPS loi nhieu lan, thu ket noi lai GPRS...");
        wakeModem();
        if (!connectMobileData() ||
            consecutiveSyncFailures >= MAX_SYNC_FAILURES_BEFORE_RECONNECT * 2) {
          BleSerial.println("Loi: GPRS khong phuc hoi, dat lai trang thai modem de khoi dong lai");
          modemReady = false;
          gpsAvailable = false;
          gpsPowered = false;
          consecutiveSyncFailures = 0;
          ++consecutiveModemFailures;
          lastModemRetryMillis = millis();
          vTaskDelay(pdMS_TO_TICKS(50));
          return;
        }
        sleepModem();
      }
    }
  }
  maybeEnterIdleLightSleep();
  vTaskDelay(pdMS_TO_TICKS(50));
}