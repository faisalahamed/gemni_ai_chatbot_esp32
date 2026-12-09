# Board & Project Details — ESP32-S3 N16R8 (`1_BLINK`)

Hardware, wiring, and firmware reference for [1_BLINK.ino](1_BLINK.ino) on the **ESP32-S3 N16R8 Core Development Board**.

---

## 1. Current Project Overview (`1_BLINK.ino`)
`1_BLINK.ino` is an all-in-one hardware verification, audio test, and Wi-Fi web-portal firmware integrating five subsystems concurrently:

1. **2.4 GHz Wi-Fi + Web Configuration Portal (`WiFi`, `WebServer`, `DNSServer`, `Preferences`):**
   - Stores Wi-Fi SSID & password permanently in ESP32 NVS flash (`Preferences` namespace `"wifi_cfg"`), with optional hardcoded fallback macros (`DEFAULT_WIFI_SSID` / `DEFAULT_WIFI_PASS`).
   - If no Wi-Fi is saved yet (or the router is unreachable within 12 seconds), automatically starts the **`ESP32-S3-Setup`** hotspot and captive web portal at **`http://192.168.4.1`**.
   - Once connected to a router, shuts down the temporary setup hotspot, displays **`IP:<LAN-IP>`** on the top line of the OLED, and serves the Wi-Fi configuration & status page at **`http://<LAN-IP>/`**.
2. **Onboard WS2812 RGB LED (`GPIO 48` / `RGB_BUILTIN`):**
   - Non-blocking (`millis()`) blink every **3 seconds** (`3000 ms` ON / `3000 ms` OFF) at brightness `64/255`, cycling through `Red → Green → Blue → Yellow → Cyan → Magenta → White`.
   - Acts as a status indicator during audio testing: solid **Red** while recording, solid **Green** during playback.
3. **SH1106G 128×64 I2C OLED Display (`SDA = GPIO 8`, `SCL = GPIO 9`, `0x3C` at `100 kHz`):**
   - Includes an **I2C Auto-Pin/Address Scanner** (`0x3C`/`0x3D` across `(8, 9)`, swapped `(9, 8)`, and adjacent pins) plus **3-second live hot-plug recovery**.
   - Renders a ~16 FPS (`60 ms`) live dashboard showing Wi-Fi IP / Setup Portal IP (`192.168.4.1`), microphone channel & volume `%`, a real-time VU meter bar with peak-hold line, speaker & active LED color, and `BOOT` button instructions.
4. **INMP441 I2S Omnidirectional Microphone (`I2S_NUM_0` RX):**
   - Captures `16,000 Hz`, `32-bit` stereo I2S frames (`I2S_MODE_STD`), inspects both Left and Right 24-bit slots to verify live signal activity (`MIC: OK` vs `CHECK WIRES`) and auto-selects active channel (`L` or `R!`).
   - Applies a running DC-offset filter and scales 24-bit audio into clean 16-bit signed PCM.
5. **MAX98357A I2S Class-D Amplifier + Speaker (`I2S_NUM_1` TX):**
   - Outputs `16,000 Hz`, `16-bit` stereo I2S frames (`[sample, sample]` on L+R) with soft fade envelopes to prevent clicks.
   - Plays a 3-note startup chime (`C5 → E5 → G5`) once at boot and **2.5-second (`40,000` samples / `80 KB`) voice recording & playback** allocated in PSRAM (`ps_malloc`, with SRAM `malloc` fallback).

### Interactive Controls (Hardware & Serial Monitor @ `115200` baud)
| Control / Input | Action |
| :--- | :--- |
| **`BOOT` Short Press (`GPIO 0`, `< 2s`)** | Records **2.5 seconds** from the INMP441 mic and plays it back through the MAX98357A speaker |
| **`BOOT` Long Hold (`GPIO 0`, `≥ 3s`)** | Opens the **`ESP32-S3-Setup`** Wi-Fi Web Portal at **`http://192.168.4.1`** anytime |
| **Serial `'w'` or `'W'`** | Opens the **`ESP32-S3-Setup`** Wi-Fi Web Portal (`http://192.168.4.1`) over Serial |
| **Serial `'b'` or `'B'`** | Plays the 3-note speaker test chime manually |
| **Serial `'r'` or `'R'`** | Triggers the 2.5-second voice record & speaker playback test |

---

## 2. Board Hardware Specifications
- **Board Name:** ESP32-S3 N16R8 Core Development Board (`YD-ESP32-S3` / `ESP32-S3-WROOM-1-N16R8`)
- **MCU:** Espressif ESP32-S3 (Dual-core Xtensa LX7, up to 240 MHz)
- **Flash:** 16 MB (`N16` — Quad SPI, 3.3V)
- **PSRAM:** 8 MB (`R8` — Octal SPI / OPI, 3.3V)
- **Wireless:** Wi-Fi 802.11 b/g/n (2.4 GHz) + Bluetooth 5 (LE)
- **Operating Voltage:** 3.3V logic
- **Important Power Note (`5VIN` / `IN-OUT` Jumper):** On `YD-ESP32-S3` Core boards, the bottom-left `5VIN`/`VIN` pin is **input-only (`0V` output on USB power)** unless the tiny onboard **`IN-OUT`** solder jumper pad is bridged. Power external 3.3V-compatible modules (including `MAX98357A`) from **`3V3`** unless `IN-OUT` is bridged.

### Onboard Peripherals & Reserved Pins
| Feature | GPIO / Label | Notes |
| :--- | :--- | :--- |
| **Onboard RGB LED (WS2812)** | `GPIO 48` (`RGB_BUILTIN`) | Addressable RGB LED (`rgbLedWrite`). Some revisions use `GPIO 38`; `YD-ESP32-S3` boards have an `RGB` solder jumper pad next to the LED. |
| **BOOT Button** | `GPIO 0` | Active-LOW (`INPUT_PULLUP`); used in firmware to trigger Mic Record & Playback. |
| **RESET Button** | `RST` / `EN` | Hardware chip reset. |
| **UART0 (Serial)** | `TX = GPIO 43`, `RX = GPIO 44` | Connected to the `UART` / `COM` USB-C port. |
| **Native USB OTG / JTAG** | `D- = GPIO 19`, `D+ = GPIO 20` | Connected to the `USB` USB-C port. |

> **Reserved Pins (Do Not Use):**
> - `GPIO 26–32`: Internal SPI Flash.
> - `GPIO 33–37`: Internal **8 MB Octal PSRAM (`R8`)** — even though `35, 36, 37` appear on the right header, never use them when OPI PSRAM is present.
> - `GPIO 0, 3, 45, 46`: Boot strapping pins (avoid wiring external pull-ups/pull-downs to `3, 45, 46`).

---

## 3. External Module Wiring (Verified Working Pins)

### Complete Left-Header Physical Map (Top → Bottom)
```text
[3V3]  --> Shared 3.3V Rail (OLED VCC + INMP441 VDD + MAX98357A VIN)
[3V3]  --> Additional 3.3V Pin
[RST]      (Reset - skip)
[ 4 ]  --> INMP441 WS        (MIC_WS_PIN)
[ 5 ]  --> INMP441 SCK       (MIC_SCK_PIN)
[ 6 ]  --> INMP441 SD        (MIC_SD_PIN)
[ 7 ]  --> MAX98357A DIN     (SPK_DIN_PIN)
[15 ]  --> MAX98357A BCLK    (SPK_BCLK_PIN)
[16 ]  --> MAX98357A LRC     (SPK_LRC_PIN)
[17 ]  --> Driven HIGH (3.3V) for optional MAX98357A SD unmute (SPK_SD_MODE_PIN)
[18 ]      (Free GPIO)
[ 8 ]  --> SH1106G OLED SDA  (DEFAULT_OLED_SDA)
[ 3 ]      (Strapping pin - skip; sits between 8 and 9!)
[46 ]      (Strapping pin - skip; sits between 8 and 9!)
[ 9 ]  --> SH1106G OLED SCL  (DEFAULT_OLED_SCL)
[10..14]   (Free GPIOs)
[5VIN]     (0V on USB unless IN-OUT jumper is soldered)
[GND]  --> Common GND Rail (OLED GND + INMP441 GND & L/R + MAX98357A GND)
```

### A. I2C OLED Display (`Adafruit_SH1106G`, 128×64, Address `0x3C`)
| OLED Pin | ESP32-S3 Pin | Notes |
| :--- | :--- | :--- |
| **VCC / VDD** | `3V3` | 3.3V power |
| **GND** | `GND` | Common ground |
| **SDA** | `GPIO 8` | I2C `SDA` (`100 kHz` bus clock) |
| **SCL / SCK** | `GPIO 9` | I2C `SCL` *(note: `3` and `46` sit physically between `8` and `9` on the header)* |

### B. INMP441 I2S Omnidirectional Microphone (`I2S_NUM_0` RX)
| INMP441 Pin | ESP32-S3 Pin | Notes |
| :--- | :--- | :--- |
| **VDD** | `3V3` | **3.3V ONLY** — never connect to `5V` |
| **GND** | `GND` | Common ground |
| **L/R** | `GND` | Selects Left channel (do not leave floating) |
| **WS** | `GPIO 4` | I2S0 Word Select (`LRCLK`, `16 kHz`) |
| **SCK** | `GPIO 5` | I2S0 Bit Clock (`BCLK`) |
| **SD** | `GPIO 6` | I2S0 Serial Data (`DOUT` → ESP32 `DIN`) |

### C. MAX98357A I2S DAC Class-D Mono Amplifier (`I2S_NUM_1` TX)
| MAX98357A Pin | ESP32-S3 Pin | Notes |
| :--- | :--- | :--- |
| **VIN** | `3V3` | Powered from `3V3` (`2.5V–5.5V` rated; use `5VIN` only if `IN-OUT` jumper is bridged) |
| **GND** | `GND` | Common ground |
| **DIN** | `GPIO 7` | I2S1 Serial Data In *(check label order on amp PCB: `LRC – BCLK – DIN`)* |
| **BCLK** | `GPIO 15` | I2S1 Bit Clock |
| **LRC** | `GPIO 16` | I2S1 Word Select (`16 kHz`) |
| **SD** | *Unconnected* or `GPIO 17` | Firmware drives `GPIO 17` `HIGH` to unmute clone boards lacking an `SD` pull-up |
| **GAIN** | *Unconnected* | Default `9 dB` gain (`GND` = `12 dB`) |
| **Speaker `+` / `-`** | 4Ω / 8Ω Speaker | Bridge-tied load (BTL) — **never connect either speaker terminal to `GND`** |

---

## 4. Software Dependencies & Arduino Configuration

### Required Libraries
- **ESP32 Core Built-in (`v4.0.0`):** `<WiFi.h>`, `<WebServer.h>`, `<DNSServer.h>`, `<Preferences.h>`, `<Wire.h>`, `<ESP_I2S.h>`, `rgbLedWrite()`
- **External Libraries (`Documents/Arduino/libraries`):**
  - `Adafruit GFX Library` (`<Adafruit_GFX.h>`)
  - `Adafruit SH110X` (`<Adafruit_SH110X.h>` — `Adafruit_SH1106G` driver)
  - `Adafruit BusIO` (dependency of `Adafruit GFX` / `SH110X`)

### Arduino IDE Settings
- **Board:** `ESP32S3 Dev Module`
- **Flash Mode:** `QIO 80MHz`
- **Flash Size:** `16MB (128Mb)`
- **Partition Scheme:** `Default 4MB with spiffs` (or `16M Flash (3MB APP/9.9MB FATFS)`)
- **PSRAM:** `OPI PSRAM`
- **Serial Monitor Baud Rate:** `115200`
- **USB CDC On Boot:** `Disabled` for `UART`/`COM` USB-C port; `Enabled` for `USB` (Native) USB-C port

### Equivalent `arduino-cli` Compile Command
```powershell
arduino-cli compile --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi .
```
