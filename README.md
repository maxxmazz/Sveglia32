# Sveglia32
*[Leggi in italiano](README.it.md)*


<a href="https://www.paypal.me/maxmazz"><img align="left" src="images/beerware-en.svg" alt="Beerware - Buy me a beer" width="230"></a>
 
**Beerware:** use it, change it, share it. If we ever meet and this project was worth it, buy me a beer — or click the mug and send me one over PayPal. 🍻

<br clear="left">

### WiFi Clock with Alarm and RGB LED Light

A WiFi clock for the **ESP32-S3** with a 1.9" colour screen, an alarm with five ringtones, an RGB LED light and an automatic night mode. Everything is configured from a built-in web page (no app, no cloud) and the most used functions are also available through two touch buttons. The 3D-printable case is published on [MakerWorld](https://makerworld.com/it/models/3869913-sveglia32#profileId-4480157).

![Sveglia32 Preview](images/preview.jpg)

## Features

### Clock and display
- Time and date from the internet (NTP): no RTC needed. Daylight saving time handled automatically, with 7 time-zone presets.
- 1.9" ST7789 IPS screen (170 × 320) driven by LovyanGFX, **double-buffered: no flicker** when the time changes.
- **4 selectable fonts**: DejaVu, thin 7-segment (drawn by the code, so it stays sharp at any size), Bebas Neue and Creato Display (anti-aliased fonts embedded in the sketch and LZ4-compressed).
- **Size (30–200 %) and position (horizontal and vertical) of the time and of the date** freely adjustable from the web page, with live preview on the screen.
- 24-hour or 12-hour format, show/hide the date, text and background colours, brightness, screen flip (180°).
- Interface and date in **English or Italian** (English by default at first power-on, then remembered).

### Night mode
- Automatic, with start and end time (also across midnight).
- Lower brightness, a different text colour (dark red by default) and optional hidden date.
- A "test" button shows it for 30 seconds.

### Alarm
- Daily alarm, set from the web page **or with the touch buttons** (blinking digits, no web page needed).
- **5 ringtones** on a passive buzzer, played without blocking the rest of the program: Classic, Crescendo, Trill, Ode to Joy, Für Elise.
- Snooze (0–30 minutes), automatic stop after 2 minutes. While it rings the screen flashes in inverted colours at full brightness, even at night.
- A bell icon with the set time appears when the alarm is on; icon position and time size are adjustable.
- Optional confirmation beeps on the buttons.

### LED light
- WS2812 strip (6 LEDs): white from warm to cool, or RGB colour (presets, hue, saturation), plus brightness.
- **Smooth fade on and off**, with adjustable duration.
- It always starts off at power-on; mode, colour and brightness are remembered.

### Controls
- Two capacitive touch buttons (`+` and `−`) with short and long press actions (see the table below).
- Calibration section in the web page: live raw readings and adjustable thresholds for each button.

### Web interface and network
- Built-in web server with two linked pages (**Clock** and **LED**). Changes show up immediately; **Save** makes them permanent (stored in flash).
- Reachable by IP or by name (`clock.local` / `orologio.local`).
- First setup through a WiFi captive portal (WiFiManager). The network can be changed later **without any button**: from the web page, or automatically after 10 minutes without WiFi; holding BOOT for 3 s also works.
- Useful messages on the serial monitor (115200 baud).

## Hardware

| Part | Pin | Notes |
|---|---|---|
| ESP32-1732S019 (ESP32-S3 + 1.9" ST7789 IPS) | – | the screen pins are fixed on the board |
| Touch button `+` | GPIO 6 | wire or copper tape |
| Touch button `−` | GPIO 4 | wire or copper tape |
| WS2812 strip, data | GPIO 21 | 330 Ω resistor in series, close to the first LED |
| WS2812 strip, power | 5 V + GND | GND shared with the board |
| Passive buzzer | GPIO 40 | other terminal to GND |

The 6 LEDs draw about 360 mA at full white (USB is enough). If the first LED flickers, add a 1N4001 diode in series with the strip's 5 V, or use a level shifter. A 100–470 µF capacitor across 5 V/GND at the start of the strip is recommended. A magnetic buzzer with a few ohms needs a 100–150 Ω resistor or a transistor.

## Touch buttons

| Situation | `+` | `−` |
|---|---|---|
| Normal | short: LED strip on/off | short: alarm on/off · long: alarm setup |
| Setting hours | short: +1 · long: go to minutes | short: −1 · long: exit without saving |
| Setting minutes | short: +1 · long: save and finish | short: −1 · long: back to hours |
| Alarm ringing | snooze | stop |

Long press ≈ 0.8 s. After 30 s without touching, the setup exits without saving.

## Build and install

1. Install the Arduino IDE and the **ESP32 core 2.0.17 or 3.3.x** (⚠️ not 4.0.0: `touchRead` returns 0).
2. Install the libraries: **LovyanGFX** (lovyan03), **WiFiManager** (tzapu), **Adafruit NeoPixel**.
3. Put `orologio_wifi.ino` and `fonts_custom.h` in the same folder (`orologio_wifi/`).
4. Select the board **ESP32S3 Dev Module**, Flash 16 MB, and a partition scheme with more space for the app (e.g. *Minimal SPIFFS*). If the serial monitor is empty, enable *USB CDC On Boot*.
5. Upload over USB.

## First use

1. Power the board. A new board starts in English and creates the WiFi network **Clock-Setup** (no password).
2. Connect to it, choose your 2.4 GHz network and enter the password (if the page does not open: `192.168.4.1`).
3. The screen shows the IP address for a few seconds. Open it (or `http://clock.local`) in a browser on the same network.
4. Pick your time zone, language and everything else, then press **Save**.

## Documentation

Operating instructions in A5 PDF format: [English](docs/Sveglia32_Instructions_EN_A5.pdf) · [Italiano](docs/Sveglia32_Istruzioni_IT_A5.pdf).

## 3D-printed case

STL/3MF files and print settings on [MakerWorld](https://makerworld.com/it/models/3869913-sveglia32#profileId-4480157).

## Notes and credits

- Libraries: [LovyanGFX](https://github.com/lovyan03/LovyanGFX), [WiFiManager](https://github.com/tzapu/WiFiManager), [Adafruit NeoPixel](https://github.com/adafruit/Adafruit_NeoPixel).
- `fonts_custom.h` is generated from **Bebas Neue** and **Creato Display**, whose font files declare the SIL Open Font License. Check the licence of any font you add before redistributing it. DejaVu comes with LovyanGFX.
- The ringtones *Ode to Joy* and *Für Elise* (Beethoven) are in the public domain.

## License

**Beerware** (Revision 42) — see [LICENSE](LICENSE). It covers the code of this project; the fonts and the libraries keep their own licenses.
