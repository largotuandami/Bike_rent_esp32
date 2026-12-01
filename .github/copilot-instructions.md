# Quy chuẩn Kỹ thuật & Firmware Mạch TDM2421 (ESP32-C3 + Quectel EG800K)

Tài liệu này quy định các bất biến phần cứng và quy tắc lập trình bắt buộc dựa trên **Tài liệu kỹ thuật chính hãng của mạch TDLOGY TDM2421 (HW Rev 2.0 / 2.1)** kết hợp với thiết kế dự án `Bike_Rental_ESP32`. Mọi thay đổi code phải tuân thủ nghiêm ngặt các quy tắc dưới đây để tránh lỗi biên dịch, lỗi mất nguồn modem, xung đột UART hoặc brick cổng nạp USB.

---

## 1. Thông số Phần cứng Mạch TDM2421 (Theo Datasheet Hãng)

- **Vi điều khiển (MCU):** `ESP32C3FH4` (Kiến trúc RISC-V 160MHz, tích hợp sẵn **4MB SPI Flash nội bộ**, hỗ trợ Wi-Fi 2.4GHz và Bluetooth/BLE).
- **Module 4G + GPS:** `Quectel EG800K` (LTE Cat 1 + GNSS/GPS).
  - **Lưu ý tính năng:** Module hỗ trợ **Data 4G, GPS, SMS**, nhưng **KHÔNG hỗ trợ gọi thoại (Voice Call)**. Không viết hoặc gọi các lệnh AT đàm thoại.
- **Nguồn cấp:**
  - Cấp nguồn qua cổng **USB Type-C** hoặc chân **VIN + GND** (`5–12 VDC`, khuyến nghị `5V`).
  - **Cảnh báo chân `VBAT`:** Chân `VBAT` là ngõ ra nguồn `3.9V` từ mạch Buck trên module để nuôi khối 4G-GPS. **Nếu đã cấp nguồn qua `VIN` hoặc USB thì TUYỆT ĐỐI KHÔNG cấp nguồn vào chân `VBAT`**. Chân `VBAT` chỉ dùng khi chạy trực tiếp từ Pin Li-ion (`3.7–4.2V`), không cấp `VIN`, và phải cấu hình chân `SIM-PWR-EN` (`GPIO2`) ở mức `LOW` (`0`).

---

## 2. Cấu hình Build, Flash & Cổng USB CDC (`platformio.ini`)

Theo hướng dẫn cấu hình của nhà sản xuất (Trang 3 tài liệu kỹ thuật):

- **Board & Framework:** `board = esp32-c3-devkitm-1` (tương đương `"ESP32C3 Dev Module"`), `framework = arduino`.
- **Bắt buộc bật USB CDC On Boot & tắt Debug Log mặc định trên UART0:**
  ```ini
  build_flags =
      -DARDUINO_USB_MODE=1
      -DARDUINO_USB_CDC_ON_BOOT=1
      -DCORE_DEBUG_LEVEL=0
  ```
  - **Lý do phần cứng:** Cổng `UART0` (`GPIO20`/`GPIO21`) đã được nối cứng trên mạch với module SIM `EG800K`.
  - Đối tượng `Serial` phải đi qua **USB Type-C (USB CDC)** để in log và nạp code.
  - Phải tắt log mặc định của ESP32-C3 (`Core Debug Level: None` / `-DCORE_DEBUG_LEVEL=0`) để dữ liệu log hệ thống không bắn vào `UART0` gây loạn lệnh AT hoặc làm treo quá trình nạp code.
- **Chế độ Flash & Partition Scheme:**
  - Chip `ESP32C3FH4` sử dụng Flash nội bộ 4MB với chế độ **DIO**:
    ```ini
    board_build.flash_mode = dio
    ```
  - Khi kích thước firmware lớn (do dùng chung `NimBLE-Arduino` và `TinyGSM`), sử dụng Partition Scheme 4MB không FS theo khuyến nghị của hãng (`No FS 4MB (2MB APP x2)` / `no_ota.csv` hoặc `huge_app.csv`).
  - Không tự ý đổi `board`, tắt `USB_CDC_ON_BOOT` hoặc đổi `flash_mode` sang `qio`.

---

## 3. Sơ đồ Chân Nội bộ & Chân Mở rộng (Pinout Bất biến)

### 3.1. Các chân nối cứng nội bộ trên PCB (CẤM dùng cho ngoại vi ngoài)

Theo Schematic HW Rev 2.0 / 2.1 (Trang 2 & 3):

| Chân ESP32-C3 | Kết nối nội bộ trên TDM2421 | Chức năng & Quy tắc điều khiển bắt buộc |
| :--- | :--- | :--- |
| **`GPIO0` (`IO0`)** | `SIM-DTR` | Chân DTR điều khiển chế độ thức/ngủ của EG800K (`AT+QSCLK=1`). Đặt `LOW` khi giao tiếp AT/HTTPS (`wakeModem()`) và `HIGH` khi rảnh giữa các nhịp sync (`sleepModem()`). **Cấm dùng cho ngoại vi khác.** |
| **`GPIO2` (`IO2`)** | `SIM-PWR-EN` | **Chân BẬT/TẮT nguồn nuôi module SIM** (`set LOW to OFF`).<br>• **Quan trọng:** Trên Rev 2.0/2.1, chân `PWRKEY` của EG800K đã được nối cố định xuống `GND` qua trở `R13 (33R)` để tự bật khi có nguồn. `GPIO2` là chân **Enable nguồn (`SIM-PWR-EN`)**, **KHÔNG PHẢI** chân nhấn nhả `PWRKEY`!<br>• Để **BẬT** module SIM (khi dùng nguồn VIN/USB): Xuất mức **`HIGH`** và **phải giữ nguyên mức `HIGH` suốt thời gian hoạt động**.<br>• Để **TẮT** nguồn module SIM: Xuất mức **`LOW`**.<br>• Để **Reset cứng** module SIM: Kéo `LOW` (`500–1000ms`), sau đó kéo lên **`HIGH`**, giữ nguyên `HIGH` và chờ `5000–8000ms` cho modem khởi động xong trước khi gửi lệnh AT.<br>• *(Lưu ý lịch sử HW: Bản Rev 1.x cũ dùng IO9 cho SIM-PWR-EN, từ Rev 2.0/2.1 đã chuyển sang **IO2**).* |
| **`GPIO21` (`TXD`)** | `SIM RX` (`UART-RX`) | Chân TX của `UART0` nối tới chân nhận dữ liệu của EG800K. |
| **`GPIO20` (`RXD`)** | `SIM TX` (`UART-TX`) | Chân RX của `UART0` nối tới chân truyền dữ liệu của EG800K. |
| **`GPIO10` (`IO10`)** | `LED Onboard` (`D6`) | LED báo trạng thái trên mạch (nối qua trở `R18 4.7kΩ` xuống `GND`). Xuất mức **`HIGH` = Sáng**, **`LOW` = Tắt**. |
| **`GPIO9` (`IO9`)** | `SW1 BOOT/USER` | Nút nhấn Boot/User (nối xuống `GND`, có tụ `C1 1nF`). Đây là **chân Strapping chọn chế độ Boot** của ESP32-C3 (nếu bị kéo `LOW` lúc reset, chip sẽ vào chế độ nạp ROM Bootloader và không chạy code). Không gắn mạch ngoài kéo `LOW` chân này khi khởi động. |
| **`GPIO18`, `GPIO19`** | `USB D-`, `USB D+` | Dành riêng cho cổng USB Type-C nội bộ (nạp code & USB CDC). **Tuyệt đối không cấu hình làm GPIO.** |
| **`GPIO11`..`GPIO17`** | `Internal SPI Flash` | Nối với Flash 4MB bên trong gói chip `ESP32C3FH4`. **Tuyệt đối cấm truy cập.** |

> **CẢNH BÁO ĐỎ TỪ NHÀ SẢN XUẤT (Trang 2):**
> Không thay đổi cấu hình 2 chân `TX` (`GPIO21`) và `RX` (`GPIO20`) cho mục đích khác, không gọi `Serial.swap()`. Giao tiếp với EG800K bắt buộc dùng duy nhất **`Serial0`**:
> ```cpp
> #define simSerial Serial0
> simSerial.begin(115200, SERIAL_8N1, 20, 21); // RX = GPIO20, TX = GPIO21
> ```
> Việc cấu hình sai có thể làm **brick chip không thể nạp lại qua cổng USB Type-C** (phải cứu bằng mode nạp UART).

### 3.2. Danh sách 7 chân IO mở rộng trên Header J8 (HDR 10x2.54)

Mạch TDM2421 chỉ đưa ra ngoài **đúng 7 chân GPIO** (cùng 3 chân nguồn `VBAT`, `VIN`, `GND`). **Tuyệt đối không sử dụng các số chân GPIO của ESP32 thường (như 16, 17, 22, 34, 35, 36, 39...)** vì chúng không tồn tại trên mạch này.

Bảng phân công 7 chân mở rộng trong dự án `Bike_Rental_ESP32` (`src/main.cpp`):

| Thứ tự J8 | Ký hiệu trên mạch | Định nghĩa trong code (`src/main.cpp`) | Chức năng trong dự án |
| :---: | :---: | :--- | :--- |
| Pin 1 | `VBAT` | — | Ngõ ra 3.9V của Buck SIM (**Không đấu nối khi dùng VIN/USB**) |
| Pin 2 | `VIN` | — | Nguồn đầu vào 5–12VDC (khuyến nghị 5V) |
| Pin 3 | `GND` | — | Mass chung (GND) |
| Pin 4 | **`IO7` (`GPIO7`)** | `RELAY_GEOFENCE_PIN` (`7`) | **Relay 4:** Cảnh báo khi xe ra ngoài vùng an toàn (Geofence) |
| Pin 5 | **`IO6` (`GPIO6`)** | `RELAY_SPEAKER_PIN` (`6`) | **Relay 3:** Loa hướng dẫn / Còi tìm xe (`FIND`/`SILENCE`) |
| Pin 6 | **`IO5` (`GPIO5`)** | `RELAY_LIGHT_PIN` (`5`) | **Relay 2:** Đèn xe (`LIGHT_ON`/`LIGHT_OFF` và bật theo trạng thái mở khóa) |
| Pin 7 | **`IO8` (`GPIO8`)** | *(Dự phòng)* | Chân IO mở rộng còn trống *(Lưu ý: GPIO8 là chân strapping trên ESP32-C3, cần mức HIGH khi boot)* |
| Pin 8 | **`IO4` (`GPIO4`)** | `RELAY_LOCK_PIN` (`4`) | **Relay 1:** Khóa / cấp nguồn xe trong thời gian thuê (`UNLOCK`/`LOCK`) |
| Pin 9 | **`IO3` (`GPIO3`)** | *(Dự phòng)* | Chân IO mở rộng còn trống (hỗ trợ ADC1) |
| Pin 10 | **`IO1` (`GPIO1`)** | `BATTERY_PIN` (`1`) | **ADC1:** Đo điện áp ắc quy/pin qua cầu phân áp |

- Mức kích Relay hiện tại: `RELAY_ACTIVE = HIGH`, `RELAY_INACTIVE = LOW`. Không tự ý đảo mức kích nếu chưa có yêu cầu thay đổi phần cứng.
- Quy tắc phối hợp điều khiển Relay & Loa (`relayEffectsTask`):
  - `GPIO4` (`RELAY_LOCK_PIN`): Bật `HIGH` khi `UNLOCK` (và đang trong vùng an toàn), tắt `LOW` khi `LOCK`, hết giờ thuê hoặc ra ngoài vùng Geofence.
  - `GPIO5` (`RELAY_LIGHT_PIN`): Bật `HIGH` khi `UNLOCK` hoặc nhận lệnh `LIGHT_ON`; tắt `LOW` khi `LOCK`, nhận lệnh `LIGHT_OFF`, hết giờ thuê hoặc ra ngoài vùng Geofence.
  - `GPIO6` (`RELAY_SPEAKER_PIN`): Dùng cho loa hướng dẫn có hẹn giờ tắt qua `relayEffectsTask` (`startSpeaker(duration)` khi vừa mở khóa và khi còn 1 phút thuê) hoặc bật/tắt còi tìm xe theo lệnh `FIND` / `SILENCE` (`findSirenEnabled`). Khi `LOCK` hoặc hết giờ thuê phải tắt cả `speakerActive` và `findSirenEnabled`.
  - `GPIO7` (`RELAY_GEOFENCE_PIN`): Bật `HIGH` khi server trả về `"inside_geofence": false` (đồng thời ngắt `GPIO4`, `GPIO5`); tắt `LOW` khi `"inside_geofence": true` hoặc khi nhận lệnh `UNLOCK` / `LOCK`.

---

## 4. Quy tắc Lập trình Modem Quectel EG800K, GPS & HTTPS

### 4.1. Khởi tạo Modem & Kết nối 4G
- Sử dụng thư viện `TinyGSM` với định nghĩa `#define TINY_GSM_MODEM_BG96` ở dòng đầu tiên trước khi `#include <TinyGSM.h>`.
- Giữ nguyên script `extra_scripts = pre:scripts/patch_tinygsm.py` trong `platformio.ini` để cấu hình SSL context (`sslversion`, `ciphersuite`, `seclevel`, `sni`, `ignorelocaltime`) tương thích với EG800K khi gọi HTTPS.
- Trước khi giao tiếp AT, phải đảm bảo `MODEM_DTR` (`GPIO0`) ở mức `LOW` và `MCU_SIM_EN_PIN` (`GPIO2`) được giữ ở mức `HIGH` đủ thời gian khởi động.
- Không gửi lệnh HTTPS hoặc GPS khi `modemReady == false`.

### 4.2. Khởi động và Giải mã Tọa độ GPS (`AT+QGPS` & `AT+QGPSLOC`)
Theo tài liệu kỹ thuật hãng (Trang 4, 5, 6):
- **Bật GPS:** Gửi lệnh `AT+QGPS=1`.
  - **Lưu ý quan trọng:** Nếu module GPS đã được bật từ trước (ví dụ ESP32 reset nhưng nguồn EG800K vẫn duy trì), module sẽ trả về **`+CME ERROR: 504`** (*Session is ongoing* — xem log mẫu trang 5 của hãng). **Không được coi mã lỗi `504` là lỗi phần cứng**, vẫn cho phép tiếp tục đọc tọa độ bằng `AT+QGPSLOC=0`.
- **Đọc vị trí định vị:** Gửi lệnh `AT+QGPSLOC=0`.
  - Chuỗi phản hồi ở `<mode>=0` có dạng:
    `+QGPSLOC: <UTC>,<latitude>,<longitude>,<hdop>,<altitude>,<fix>,<cog>,<spkm>,<spkn>,<date>,<nsat>`
    Ví dụ thực tế từ tài liệu hãng:
    `+QGPSLOC: 091644.00,1051.1155N,10647.0237E,1.32,37.4,3,,0.022,0.012,101024,23`
  - **Định dạng tọa độ ở `<mode>=0` (NMEA GNRMC format):**
    - **Vĩ độ (`<latitude>`):** `ddmm.mmmmN/S`
      - `dd`: Độ vĩ độ (`00`–`89`), ví dụ `1051.1155N` $\rightarrow$ `10` độ.
      - `mm.mmmm`: Phút vĩ độ (`00.0000`–`59.9999`), ví dụ `51.1155` phút.
      - Bán cầu: `N` (Bắc, dương `+`) hoặc `S` (Nam, âm `-`).
    - **Kinh độ (`<longitude>`):** `dddmm.mmmmE/W`
      - `ddd`: Độ kinh độ (`000`–`179`), ví dụ `10647.0237E` $\rightarrow$ `106` độ.
      - `mm.mmmm`: Phút kinh độ (`00.0000`–`59.9999`), ví dụ `47.0237` phút.
      - Bán cầu: `E` (Đông, dương `+`) hoặc `W` (Tây, âm `-`).
  - **Công thức quy đổi sang độ thập phân (Decimal Degrees) trước khi gửi lên Server:**
    $$\text{decimal\_degrees} = \text{degrees} + \frac{\text{minutes}}{60.0}$$
    *(Đổi dấu thành âm nếu bán cầu là `S` hoặc `W`. Kiểm tra `minutes` nằm trong khoảng `[0, 60)` trước khi nhận kết quả).*
  - *(Ghi chú thêm: EG800K cũng hỗ trợ `AT+QGPSLOC=2` trả về trực tiếp độ thập phân `(-)dd.ddddd,(-)ddd.ddddd`, nhưng nếu dùng `AT+QGPSLOC=0` thì bắt buộc phải qua hàm `parseGpsCoordinate()`).*

---

## 5. Lưu phiên thuê bền vững (chống mất phiên khi mất nguồn/reset)

- Trạng thái thuê **không được chỉ nằm trong RAM/`millis()`**. Phiên thuê được lưu vào NVS bằng `Preferences` (namespace `"rental"`, khóa `active`, `remain`, `end`, `light`, `cmdid`).
- Mọi chỗ thay đổi `isBikeUnlocked` phải đồng bộ NVS:
  - Mở khóa / gia hạn (`UNLOCK`) hoặc khôi phục từ server $\rightarrow$ `saveRentalState()` (chỉ ghi NVS khi trạng thái đổi hoặc đủ chu kỳ 60 s để tránh mòn Flash).
  - Khóa (`LOCK`), hết giờ thuê, hoặc server xác nhận `is_rented == false` $\rightarrow$ `clearRentalState()`.
  - Khi ra ngoài Geofence (`geofenceBlocked = true`), chỉ tạm ngắt relay khóa/đèn và bật còi Geofence, **không xóa phiên thuê** để tránh xung đột với server và không mất tiền khi xe quay lại trong vùng.
- `setup()` phải gọi `restoreRentalState()` **trước** `setupModem()` để bật lại relay cho khách ngay khi khởi động, không chờ 4G. Nếu `setupModem()` thất bại hoặc mất GPRS kéo dài, `loop()` phải tự retry kết nối lại thay vì kẹt `modemReady == false`.
- Chỉ tin cậy `is_rented == false` từ `/api/sync/` khi HTTP status là `200` và JSON có đủ khóa `is_rented`, `remaining_seconds`.
- Mỗi lệnh từ server phải có `command_id`; ESP32 lưu `lastHandledCommandId` chống chạy lặp lệnh và gửi `?ack=<command_id>` (tự gửi kèm ở lần sync kế tiếp nếu gói ACK bị rớt).
- Giờ UTC thật lấy từ `server_epoch` trong JSON `/api/sync/` (dự phòng header `Date` qua `parseHttpDate()`). Checkpoint `remain` mỗi `RENTAL_SAVE_INTERVAL_MS` (60 s).
- **Chế độ tiết kiệm ắc quy (3 mức):**
  - Gộp GPS vào `/api/sync/<bike_id>/?lat=...&lon=...` để chỉ mở 1 kết nối HTTPS mỗi nhịp.
  - Chỉ bật GPS (`AT+QGPS=1`) khi đang thuê, khi server bật `gps_enabled`, trong 3 phút đầu sau khi khóa, hoặc kiểm tra định kỳ 30 phút/lần ban ngày; còn lại tắt bằng `AT+QGPSEND`.
  - Tắt BLE tự động sau 5 phút nếu không có client kết nối, hạ CPU xuống 80MHz, tắt `MCU_LED` sau khi khởi động xong, dùng `AT+QSCLK=1` + `AT+CEDRXS=1,4,"0001"` + `GPIO0` (`MODEM_DTR`) cho modem ngủ giữa các nhịp sync, và dùng `esp_light_sleep_start()` giữa các nhịp sync sau khi BLE đã tắt (tự tính thức đúng mốc cảnh báo 2 phút, checkpoint NVS và hết giờ thuê).
  - Khi server trả `sleep_seconds >= 60` trong khung giờ ngủ đêm (chỉ khi xe đang khóa và không còn lệnh/ACK chờ):
    - Ở chế độ nguồn **`VBAT` (`TDM2421_POWER_VIA_VBAT = 1`)**: luôn giữ `GPIO2 = LOW`, tắt GPS (`AT+QGPSEND`), gửi `AT+CFUN=0` + `AT+QSCLK=1`, kéo `GPIO0` (`MODEM_DTR`) lên `HIGH` và khóa giữ cả `GPIO0` (`HIGH`) lẫn `GPIO2` (`LOW`) bằng `gpio_hold_en()` + `gpio_deep_sleep_hold_en()` suốt Deep Sleep. Khi thức dậy ở đầu `setup()` bắt buộc gọi `gpio_deep_sleep_hold_dis()`, `gpio_hold_dis(GPIO_NUM_2)`, `gpio_hold_dis(GPIO_NUM_0)`, rồi gửi `AT+CFUN=1` chờ `SIM_READY` trước `modem.init()`.
    - Ở chế độ nguồn `VIN` (`TDM2421_POWER_VIA_VBAT = 0`): tắt GPS, kéo `GPIO2 = LOW` + `gpio_hold_en(GPIO_NUM_2)` + `gpio_deep_sleep_hold_en()` rồi vào `esp_deep_sleep_start()`.

---

## 6. Đa nhiệm (FreeRTOS), Thời gian, Bộ nhớ & An toàn

- **Quản lý thời gian & Task:**
  - Không dùng `delay()` chặn luồng dài trong `loop()` hoặc trong FreeRTOS task (`relayEffectsTask`). Chỉ được dùng `delay()` có chủ đích trong hàm khởi tạo `setupModem()` khi khởi động phần cứng.
  - Mọi phép so sánh thời gian với `millis()` (`rentalEndTime`, `speakerOffMillis`, `lastSyncMillis`) phải dùng phép trừ có ép kiểu `static_cast<long>(now - targetMillis) >= 0` để chống lỗi tràn số (rollover).
  - Mọi vòng lặp chờ phản hồi UART AT và HTTPS (`readServerResponse`) bắt buộc phải có `deadline` (timeout hữu hạn), không dùng vòng lặp `while` chờ vô hạn, và phải gọi `client.stop()` để đóng kết nối sau khi đọc xong.
- **Quản lý bộ nhớ & Ngắt (ISR):**
  - Giới hạn độ dài buffer chuỗi log BLE (`recentLog`) và kiểm tra lỗi `deserializeJson()` trước khi truy cập dữ liệu JSON.
  - Nếu sử dụng ngắt (`attachInterrupt`), hàm ISR bắt buộc phải có `IRAM_ATTR`, thực thi ngắn gọn, tuyệt đối không gọi `Serial`, `BleSerial`, `delay()` hoặc cấp phát động trong ISR.
- **Quy trình kiểm tra biên dịch bắt buộc:**
  - Sau mỗi lần chỉnh sửa code trong `src/`, `include/`, `lib/`, `scripts/` hoặc `platformio.ini`, phải chạy lệnh kiểm tra biên dịch:
    ```bash
    pio run
    ```
  - Đảm bảo biên dịch thành công (`[SUCCESS]`) trước khi hoàn tất.
  - **Không tự ý chạy lệnh nạp code (`pio run -t upload`) hoặc xóa Flash (`erase`)** khi người dùng chưa yêu cầu trực tiếp.

