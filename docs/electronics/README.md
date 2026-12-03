# Hardwarová dokumentace IO expanderu / IO Expander Hardware Documentation

*(AW9523B + tlačítka / buttons + KY-040)*

---

## 🇨🇿 Česky

Tento dokument popisuje všechny mikrokontroléry, moduly, pasivní součástky a přesné zapojení pinů pro hardwarové ovládací prvky (3 tlačítka a rotační enkodér) v projektu **OpenFrontBase**. Popis chování ovládání najdeš v [`docs/controls/README.md`](../controls/README.md).

### 1. Použité moduly a mikrokontroléry

| Komponenta | Přesný název / typ | Role v projektu | Dokumentace / odkaz |
| :--- | :--- | :--- | :--- |
| **Hlavní deska (MCU + displej)** | **Waveshare ESP32-S3-Touch-LCD-4.3** | Hlavní mikrokontrolér (ESP32-S3, 3.3 V logika), 4.3" RGB displej, kapacitní dotyk `GT911`, onboard expander `CH422G` | [Waveshare Docs](https://docs.waveshare.com/ESP32-S3-Touch-LCD-4.3) |
| **I2C IO expander** | **Waveshare AW9523B IO Expansion Board** | 16kanálový I2C GPIO expander (Port A = `P0_0–P0_7`, Port B = `P1_0–P1_7`) pro čtení tlačítek a enkodéru | [Waveshare Product](https://www.waveshare.com/aw9523b-io-expansion-board.htm) |
| **Rotační enkodér** | **KY-040** (Drátek) | Mechanický inkrementální rotační enkodér s tlačítkem (`SW`) a integrovanými 10 kΩ pull-upy na `CLK` a `DT` | [Drátek.cz](https://dratek.cz/arduino-platforma/837-rotacni-enkoder.html) |

### 2. Soupis součástek v obvodu IO expanderu (BOM)

| Součástka | Hodnota / popis | Počet | Účel v obvodu |
| :--- | :--- | :---: | :--- |
| **Tlačítko (mikrospínač)** | 4pinové taktilní tlačítko (1× červené, 2× bílé) | 3 ks | Uživatelská tlačítka 1–3 (spínají proti `GND`, logika Active-LOW) |
| **Rezistor** | **10 kΩ** (hnědá-černá-oranžová-zlatá) | 4 ks | Externí pull-up rezistory na 3.3 V pro 3 tlačítka (`PA1–PA3`) a tlačítko enkodéru `SW` (`PB1`) |
| **Rezistor** | **10 kΩ** (hnědá-černá-oranžová-zlatá) | 2 ks | Sériové rezistory RC dolnopropustného filtru na `CLK` (`PB3`) a `DT` (`PB2`) |
| **Keramický kondenzátor** | **22 nF** (označení **`223`**) | 6 ks | Hardwarové odrušení zákmitů (debounce) proti `GND` — 3× tlačítka, 3× enkodér (`CLK`, `DT`, `SW`) |

### 3. Připojení IO expanderu k ESP32-S3 (I2C sběrnice)

IO expander je připojen na sdílenou hardwarovou I2C sběrnici desky **ESP32-S3-Touch-LCD-4.3**.

| Pin na AW9523B | Pin na ESP32-S3-Touch-LCD-4.3 | Poznámka |
| :--- | :--- | :--- |
| **VCC** | **3.3 V** | **Přísně 3.3 V!** (ESP32-S3 není 5V tolerantní; pull-upy I2C na AW9523B jsou vyvedené na jeho `VCC`) |
| **GND** | **GND** | Společná zem |
| **SDA** | **GPIO 8** | Sdílená I2C sběrnice |
| **SCL** | **GPIO 9** | Sdílená I2C sběrnice |
| **INT** | *nepřipojeno* | Volitelně lze připojit na `GPIO 6`; aktuálně se používá polling |
| **RST** | *nepřipojeno* | Necháno nezapojené (interně v provozním stavu) |

#### Přehled zařízení na sdílené I2C sběrnici (ověřeno I2C skenem)

| Zařízení | 7bitová I2C adresa | Popis |
| :--- | :--- | :--- |
| **AW9523B** (externí) | **`0x58`** *(ověřeno, Chip ID `0x23`)* | Externí IO expander (jumpery A0/A1 ve výchozí poloze) |
| **GT911** (onboard) | **`0x5D`** *(příp. `0x14`)* | Kapacitní dotykový panel displeje |
| **CH422G** (onboard) | **`0x24`, `0x38`** *(obsazuje `0x20–0x27` a `0x30–0x3F`)* | Onboard expander pro reset displeje, podsvícení, SD CS atd. |

Adresy se navzájem nekryjí.

### 4. Zapojení součástek na pinech AW9523B

Na desce Waveshare AW9523B odpovídá **Port A (`PA0–PA7`)** registru **`Port 0` (`P0_0–P0_7`)** a **Port B (`PB0–PB7`)** registru **`Port 1` (`P1_0–P1_7`)**.

#### Tlačítka — Port A (`P0`, registr vstupů `0x00`)

Každé tlačítko je zapojeno v logice **Active-LOW** (v klidu `HIGH` = 3.3 V, po stisku `LOW` = 0 V):
- jedna strana tlačítka → `GND`,
- druhá strana tlačítka → pin expanderu + **10 kΩ pull-up na 3.3 V** + **22 nF (`223`) na `GND`**.

| Pin na desce | Datasheet pin | Bit (reg. `0x00`) | Připojený prvek | Funkce ovládání | Pasivní prvky |
| :--- | :--- | :---: | :--- | :--- | :--- |
| **PA1** | `P0_1` | bit 1 | **Červené tlačítko** (tlačítko 1) | Krátce **All** / dlouze **Status Agenta** | 10 kΩ pull-up na 3.3 V, 22 nF (`223`) na GND |
| **PA2** | `P0_2` | bit 2 | **Bílé tlačítko uprostřed** (tlačítko 2) | Krátce **Wallpaper** / dlouze **zhasnutí displeje** | 10 kΩ pull-up na 3.3 V, 22 nF (`223`) na GND |
| **PA3** | `P0_3` | bit 3 | **Bílé tlačítko vlevo** (tlačítko 3) | **Nastavení** (druhý stisk zpět na poslední stránku) | 10 kΩ pull-up na 3.3 V, 22 nF (`223`) na GND |

#### Rotační enkodér KY-040 — Port B (`P1`, registr vstupů `0x01`)

Napájení modulu KY-040: `+` → **3.3 V**, `GND` → **GND**.

| Pin na desce | Datasheet pin | Bit (reg. `0x01`) | Pin na KY-040 | Pasivní prvky a funkce |
| :--- | :--- | :---: | :--- | :--- |
| **PB1** | `P1_1` | bit 1 | **SW** (stisk osy) | **10 kΩ pull-up na 3.3 V** (externí) + **22 nF (`223`) na GND**, Active-LOW (výběr/uložení v Nastavení) |
| **PB2** | `P1_2` | bit 2 | **DT** (signál B) | **10 kΩ v sérii** + **22 nF (`223`) na GND** (RC filtr, $\tau \approx 220\,\mu\text{s}$); pull-up 10 kΩ je na modulu KY-040 |
| **PB3** | `P1_3` | bit 3 | **CLK** (signál A) | **10 kΩ v sérii** + **22 nF (`223`) na GND** (RC filtr, $\tau \approx 220\,\mu\text{s}$); pull-up 10 kΩ je na modulu KY-040 |

#### Schéma zapojení (Wokwi)

![Schéma zapojení IO expanderu](IO%20expander%20part%20(Wokwi.com).png)

*(Pozn.: ve schématu jsou keramické kondenzátory `223` znázorněny jako `capacitor Breakout`; oproti obrázku byl fyzicky doplněn externí 10 kΩ pull-up rezistor na pin `SW` / `PB1`.)*

### 5. Důležité technické a bezpečnostní poznámky

1. **AW9523B nemá interní pull-up rezistory:** Všechny používané vstupy musí mít externí pull-up (což je u všech 6 použitých pinů splněno). Nepoužité piny (`PA0`, `PA4–PA7`, `PB0`, `PB4–PB7`) jsou v režimu `INPUT` a plavou, proto je firmware ignoruje.
2. **Výchozí stav po zapnutí napájení:** AW9523B má po resetu registry směru `Config_Port0 (0x04)` a `Config_Port1 (0x05)` nastavené na `0x00` (všechny piny jako **výstupy**). Firmware musí ihned po startu zapsat `0xFF` do `0x12`, `0x13` (režim GPIO) a `0xFF` do `0x04`, `0x05` (všechny piny jako **vstupy**).
3. **Napěťové úrovně:** Celý obvod (ESP32-S3, AW9523B, KY-040 i pull-upy) běží jednotně na **3.3 V**.
4. **Diagnostický test:** Funkčnost celého zapojení byla ověřena samostatným testovacím sketchem [`firmware/test_io_expander/test_io_expander.ino`](../../firmware/test_io_expander/test_io_expander.ino) (I2C scan, ověření Chip ID `0x23`, klidové napětí 3.3 V na všech 6 pinech, stisk všech 4 tlačítek i otáčení enkodéru `+1` / `-1`).

---

## 🇬🇧 English

This document describes all microcontrollers, modules, passive components, and exact pin assignments for the physical hardware controls (3 buttons and a rotary encoder) in the **OpenFrontBase** project. For control behavior and navigation logic, see [`docs/controls/README.md`](../controls/README.md).

### 1. Modules and Microcontrollers Used

| Component | Exact Model / Type | Role in Project | Documentation / Link |
| :--- | :--- | :--- | :--- |
| **Main Board (MCU + Display)** | **Waveshare ESP32-S3-Touch-LCD-4.3** | Main microcontroller (ESP32-S3, 3.3 V logic), 4.3" RGB display, `GT911` capacitive touch, onboard `CH422G` expander | [Waveshare Docs](https://docs.waveshare.com/ESP32-S3-Touch-LCD-4.3) |
| **I2C IO Expander** | **Waveshare AW9523B IO Expansion Board** | 16-channel I2C GPIO expander (Port A = `P0_0–P0_7`, Port B = `P1_0–P1_7`) for reading buttons and the encoder | [Waveshare Product](https://www.waveshare.com/aw9523b-io-expansion-board.htm) |
| **Rotary Encoder** | **KY-040** (Drátek) | Mechanical incremental rotary encoder with push button (`SW`) and onboard 10 kΩ pull-ups on `CLK` and `DT` | [Drátek.cz](https://dratek.cz/arduino-platforma/837-rotacni-enkoder.html) |

### 2. Bill of Materials (BOM — IO Expander Circuit)

| Component | Value / Description | Qty | Purpose |
| :--- | :--- | :---: | :--- |
| **Push Button (Tactile Switch)** | 4-pin tactile button (1× red, 2× white) | 3 pcs | User buttons 1–3 (switch to `GND`, Active-LOW logic) |
| **Resistor** | **10 kΩ** (brown-black-orange-gold) | 4 pcs | External 3.3 V pull-up resistors for the 3 buttons (`PA1–PA3`) and encoder switch `SW` (`PB1`) |
| **Resistor** | **10 kΩ** (brown-black-orange-gold) | 2 pcs | Series resistors for the RC low-pass filter on `CLK` (`PB3`) and `DT` (`PB2`) |
| **Ceramic Capacitor** | **22 nF** (marked **`223`**) | 6 pcs | Hardware debounce capacitors to `GND` — 3× buttons, 3× encoder (`CLK`, `DT`, `SW`) |

### 3. Connecting the IO Expander to ESP32-S3 (I2C Bus)

The IO expander is connected to the shared hardware I2C bus of the **ESP32-S3-Touch-LCD-4.3** board.

| AW9523B Pin | ESP32-S3-Touch-LCD-4.3 Pin | Notes |
| :--- | :--- | :--- |
| **VCC** | **3.3 V** | **Strictly 3.3 V!** (ESP32-S3 is not 5V tolerant; AW9523B I2C pull-ups are tied to its `VCC`) |
| **GND** | **GND** | Common ground |
| **SDA** | **GPIO 8** | Shared I2C bus |
| **SCL** | **GPIO 9** | Shared I2C bus |
| **INT** | *not connected* | Optionally connectable to `GPIO 6`; polling is used currently |
| **RST** | *not connected* | Left unconnected (internally in normal operating state) |

#### Shared I2C Bus Devices (Verified via I2C Scan)

| Device | 7-bit I2C Address | Description |
| :--- | :--- | :--- |
| **AW9523B** (external) | **`0x58`** *(verified, Chip ID `0x23`)* | External IO expander (A0/A1 jumpers at default) |
| **GT911** (onboard) | **`0x5D`** *(or `0x14`)* | Capacitive touch controller |
| **CH422G** (onboard) | **`0x24`, `0x38`** *(occupies `0x20–0x27` & `0x30–0x3F`)* | Onboard expander for display reset, backlight, SD CS, etc. |

There are no I2C address conflicts.

### 4. Pin Mapping on AW9523B

On the Waveshare AW9523B board, **Port A (`PA0–PA7`)** maps to **`Port 0` (`P0_0–P0_7`)** and **Port B (`PB0–PB7`)** maps to **`Port 1` (`P1_0–P1_7`)**.

#### Buttons — Port A (`P0`, Input Register `0x00`)

Each button uses **Active-LOW** logic (idle `HIGH` = 3.3 V, pressed `LOW` = 0 V):
- one side of the button → `GND`,
- other side → expander pin + **10 kΩ pull-up to 3.3 V** + **22 nF (`223`) to `GND`**.

| Board Pin | Datasheet Pin | Bit (reg. `0x00`) | Connected Element | Control Function | Passive Components |
| :--- | :--- | :---: | :--- | :--- | :--- |
| **PA1** | `P0_1` | bit 1 | **Red button** (Button 1) | Short press: **All** / Long press: **Agent Status** | 10 kΩ pull-up to 3.3 V, 22 nF (`223`) to GND |
| **PA2** | `P0_2` | bit 2 | **Middle white button** (Button 2) | Short press: **Wallpaper** / Long press: **Display off** | 10 kΩ pull-up to 3.3 V, 22 nF (`223`) to GND |
| **PA3** | `P0_3` | bit 3 | **Left white button** (Button 3) | **Settings** (second press returns to last page) | 10 kΩ pull-up to 3.3 V, 22 nF (`223`) to GND |

#### Rotary Encoder KY-040 — Port B (`P1`, Input Register `0x01`)

KY-040 module power: `+` → **3.3 V**, `GND` → **GND**.

| Board Pin | Datasheet Pin | Bit (reg. `0x01`) | KY-040 Pin | Passive Components & Function |
| :--- | :--- | :---: | :--- | :--- |
| **PB1** | `P1_1` | bit 1 | **SW** (push button) | **10 kΩ external pull-up to 3.3 V** + **22 nF (`223`) to GND**, Active-LOW (select/save in Settings) |
| **PB2** | `P1_2` | bit 2 | **DT** (signal B) | **10 kΩ in series** + **22 nF (`223`) to GND** (RC filter, $\tau \approx 220\,\mu\text{s}$); 10 kΩ pull-up onboard KY-040 |
| **PB3** | `P1_3` | bit 3 | **CLK** (signal A) | **10 kΩ in series** + **22 nF (`223`) to GND** (RC filter, $\tau \approx 220\,\mu\text{s}$); 10 kΩ pull-up onboard KY-040 |

#### Wiring Diagram (Wokwi)

![IO Expander Wiring Diagram](IO%20expander%20part%20(Wokwi.com).png)

*(Note: in the diagram, the `223` ceramic capacitors are represented as `capacitor Breakout`; an external 10 kΩ pull-up resistor was physically added on `SW` / `PB1`. Czech labels in the image: **"strana pro tlačítka"** = side for buttons (`Port A` / `PA`), **"strana pro enkodér"** = side for encoder (`Port B` / `PB`).)*

### 5. Important Technical and Safety Notes

1. **AW9523B has no internal pull-up resistors:** All active inputs require external pull-ups (provided on all 6 used pins). Unused pins (`PA0`, `PA4–PA7`, `PB0`, `PB4–PB7`) remain floating in `INPUT` mode and are ignored by firmware.
2. **Power-up default state:** After reset, AW9523B defaults `Config_Port0 (0x04)` and `Config_Port1 (0x05)` to `0x00` (all pins configured as **outputs**). Firmware must immediately write `0xFF` to `0x12`, `0x13` (GPIO mode) and `0xFF` to `0x04`, `0x05` (all pins as **inputs**).
3. **Voltage levels:** The entire circuit (ESP32-S3, AW9523B, KY-040, and pull-ups) operates uniformly at **3.3 V**.
4. **Diagnostic test:** The entire circuit was verified using the standalone test sketch [`firmware/test_io_expander/test_io_expander.ino`](../../firmware/test_io_expander/test_io_expander.ino) (I2C scan, Chip ID `0x23` verification, 3.3 V idle state on all 6 pins, all 4 button presses, and `+1` / `-1` encoder rotation).
