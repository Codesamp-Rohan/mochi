<div align="center">

# 🍡 Mochi

**A tiny desk companion with glowing robot eyes, built by hand from scratch.**

It looks around, blinks, reacts, plays games, shows your status and reminds you about meetings.
You control it from your phone. No soldering, no app install, just a browser.

<img src="docs/mochi-hero.gif" alt="Mochi blinking and looking around" width="360">

![ESP32-C3](https://img.shields.io/badge/ESP32--C3-SuperMini-E7352C?style=for-the-badge&logo=espressif&logoColor=white)
![Display](https://img.shields.io/badge/Display-1.28%22%20GC9A01-00e5ff?style=for-the-badge)
![Arduino](https://img.shields.io/badge/Arduino-IDE-00878F?style=for-the-badge&logo=arduino&logoColor=white)
![No solder](https://img.shields.io/badge/Soldering-none-ff4696?style=for-the-badge)
![License](https://img.shields.io/badge/License-MIT-yellow?style=for-the-badge)

</div>

---

## ✨ What Mochi can do

| | Feature | What happens |
|---|---|---|
| 👀 | **Alive eyes** | Two glowing eyes that look around on their own: glances, darting, double-takes, curious stares, shy blushes, squash-and-stretch and random blinks. Nothing repeats the same way twice |
| 🎭 | **25 reactions** | Like, love, bubbles, rainbow, confetti, dizzy, fireworks, star eyes, party, kiss, hug, puppy eyes, laugh, eye roll, silly, crazy, smirk, rain, snow, sunshine, thunder, coffee, focus, ping, wave |
| 👆 | **Follows your finger** | Drag on the dashboard and the eyes track you live |
| 🤗 | **Pet & tickle** | Hold to pet it (blush and floating hearts), tap for a surprise, triple-tap to make it giggle |
| ✊ | **Rock-paper-scissors** | Fists bounce while Mochi counts *rock… paper… scissors!*, then it celebrates or sulks. The score is tracked |
| 😤 | **Has feelings** | Gets sleepy when idle, pouts with a little *"hmph"* if you ignore it, sleeps at night and wakes up surprised in the morning |
| 💬 | **Status sign** | Show a short message like *"In a call, back at 3"* in a clean monospace font |
| 📅 | **Google Calendar** | Shows a next-meeting card, rings a bell 5 minutes before each meeting, switches to an "In a meeting" screen during one, and gives a calendar view on demand. Long titles scroll like a marquee |
| 🖐 | **Touch pad** *(optional)* | A ₹30 TTP223 pad lets you pet Mochi itself, not just your phone |

---

## 🧰 Hardware

| Part | Notes | Approx. price (India) |
|---|---|---|
| **ESP32-C3 SuperMini** | Wi-Fi, USB-C, tiny | ₹250–350 |
| **1.28" round TFT (GC9A01, 240×240)** | 7-pin SPI version, no BLK pin | ₹350–450 |
| **Female–female Dupont wires** | 10 cm | ₹50 |
| **USB-C data cable** | Must carry data, not just power | — |
| *TTP223 touch pad* (optional) | For petting Mochi directly | ₹30 |
| *1-to-2 Dupont splitter / mini breadboard* (optional) | To share 3V3 and GND with the touch pad | ₹30 |

> 💡 **Optional battery:** a protected 1000–1200 mAh LiPo + TP4056 USB-C charger (with protection) + slide switch → SuperMini **5V/GND**. The charger needs soldering, so a local repair shop can do it in five minutes. Turn the switch **off** before plugging USB into the SuperMini.

---

## 🔌 Wiring

### Display → ESP32-C3 SuperMini
| Display pin | SuperMini pin | Purpose |
|---|---|---|
| VCC | **3V3** | Power (never 5V) |
| GND | **GND** | Ground |
| SCL | **GPIO 4** | SPI clock |
| SDA | **GPIO 6** | SPI data (MOSI) |
| DC  | **GPIO 10** | Data/command |
| CS  | **GPIO 7** | Chip select |
| RST | **GPIO 3** | Reset |

### Touch pad (optional)
| TTP223 | SuperMini |
|---|---|
| VCC | 3V3 (shared) |
| GND | GND (shared) |
| I/O | **GPIO 5** |

> ⚠️ Avoid GPIO **2, 8, 9** (boot/strapping pins), **18, 19** (USB) and **20, 21** (serial). GPIO 8 is the onboard LED and GPIO 9 is the BOOT button.

```mermaid
flowchart LR
    subgraph ESP["ESP32-C3 SuperMini"]
        P3V3[3V3]
        PGND[GND]
        P4[GPIO 4]
        P6[GPIO 6]
        P10[GPIO 10]
        P7[GPIO 7]
        P3[GPIO 3]
        P5[GPIO 5]
    end
    subgraph LCD["GC9A01 round display"]
        VCC
        GND
        SCL
        SDA
        DC
        CS
        RST
    end
    subgraph TP["TTP223 (optional)"]
        TVCC[VCC]
        TGND[GND]
        TIO[I/O]
    end
    P3V3 --> VCC
    PGND --> GND
    P4 --> SCL
    P6 --> SDA
    P10 --> DC
    P7 --> CS
    P3 --> RST
    P3V3 -.-> TVCC
    PGND -.-> TGND
    P5 -.-> TIO
```

---

## 🏗️ How it works

```mermaid
flowchart LR
    Phone["📱 Phone browser<br/>(dashboard)"] -- "Wi-Fi hotspot<br/>HTTP" --> Mochi["🍡 Mochi<br/>ESP32-C3"]
    Mochi -- "SPI 20 MHz" --> Screen["🔵 Round display"]
    Touch["🖐 TTP223"] -- GPIO 5 --> Mochi
    Mochi -- "HTTPS every 5 min<br/>(background task)" --> GAS["☁️ Google Apps Script"]
    GAS --> Cal["📅 Google Calendar"]
```

- **Phone hotspot as the network.** Mochi joins your phone's hotspot, so the phone and Mochi are on the same network wherever you go. If the hotspot can't be found, Mochi creates its own Wi-Fi network called `Mochi`.
- **Dashboard served by Mochi.** A single HTML page is stored in flash, with no app and no cloud. Open the IP shown on screen in Chrome.
- **Smooth graphics on a tiny chip.** Frames are drawn into a half-screen (240×120) buffer and pushed in two bands. Web requests are handled between the bands, so taps feel instant.
- **Calendar without blocking.** A FreeRTOS background task fetches the calendar over HTTPS, so the eyes never freeze while it waits.

---

## 🚀 Getting started

### 1. Arduino IDE setup
1. Install **Arduino IDE 2.x**.
2. **Boards Manager:** install **esp32 by Espressif Systems**, version **3.x** (recommended; newer SuperMini chips need it).
3. **Library Manager:** install
   - `Adafruit GC9A01A`
   - `Adafruit GFX Library`
   - `ArduinoJson` by Benoit Blanchon (**v7**)
4. **Tools** menu:

| Setting | Value |
|---|---|
| Board | ESP32C3 Dev Module |
| USB CDC On Boot | **Enabled** |
| Flash Mode | **DIO** |
| Upload Speed | 115200 |
| Partition Scheme | **Huge APP (3MB No OTA)** |

### 2. Configure
Open `mochi/mochi.ino` and fill in the top of the file:

```cpp
const char* WIFI_SSID = "YourHotspotName";
const char* WIFI_PASS = "YourHotspotPassword";
const char* CAL_URL   = "https://script.google.com/macros/s/XXXX/exec?key=YOUR_SECRET"; // optional
```

> 📶 **Pixel / Android hotspot:** turn on **Extend compatibility** (2.4 GHz) and use **WPA2**. The ESP32-C3 can't see 5 GHz-only hotspots.

### 3. Upload
Plug in, select the port and click **Upload**. On first boot Mochi shows its IP address. Open `http://<that-ip>` in Chrome on your phone, and turn off mobile data if the page doesn't load.

---

## 📅 Google Calendar (optional)

Mochi reads your calendar through a tiny **Google Apps Script** web app, so no API keys or OAuth live on the device.

1. Go to [script.google.com](https://script.google.com) → **New project** → paste [`apps-script/Code.gs`](apps-script/Code.gs):

```javascript
const SECRET = 'change-this-to-something-random';

function doGet(e) {
  if (!e || !e.parameter || e.parameter.key !== SECRET) return json({ error: 'unauthorized' });
  const now = new Date();
  const until = new Date(now.getTime() + 24 * 60 * 60 * 1000);
  const events = CalendarApp.getAllCalendars()
    .flatMap(cal => cal.getEvents(now, until))
    .sort((a, b) => a.getStartTime() - b.getStartTime())
    .filter(ev => !ev.isAllDayEvent())
    .slice(0, 3)
    .map(ev => ({
      title: ev.getTitle().substring(0, 40),
      start: Math.floor(ev.getStartTime().getTime() / 1000),
      end:   Math.floor(ev.getEndTime().getTime() / 1000)
    }));
  return json({ now: Math.floor(now.getTime() / 1000), events: events });
}

function json(obj) {
  return ContentService.createTextOutput(JSON.stringify(obj))
    .setMimeType(ContentService.MimeType.JSON);
}
```

2. **Deploy → New deployment → Web app.** Set **Execute as:** Me and **Who has access:** Anyone.
3. Copy the URL that ends in **`/exec`**, add `?key=YOUR_SECRET`, and paste it into `CAL_URL`.
4. Test it in an incognito tab. You should see `{"now":…,"events":[…]}`.

> 🔒 Keep the `/exec` link and secret private. Don't use the `/dev` (Head) link or the `script.googleusercontent.com` redirect link; neither works from the device.
> After editing the script, use **Deploy → Manage deployments → ✏️ → New version**, or your changes won't go live.
> Work calendar in Outlook? Publish it as an ICS link and add it to Google Calendar via **Other calendars → From URL**. Check your company's IT policy first.

---

## 📱 Dashboard

| Section | What it does |
|---|---|
| **Eyes / Status** | Switch between the animated face and your status message |
| **Status message** | Up to 60 characters, any colour, wrapped and centred |
| **Calendar** | **Show calendar** (15 s agenda) · **Refresh** |
| **Look** | Drag a dot and Mochi's eyes follow it |
| **Pet** | Hold to pet · tap · triple-tap to tickle |
| **Rock Paper Scissors** | Play, see the score, reset it |
| **Reactions** | 25 reactions in six groups |
| **Eye colour** | Any colour; the glow, glint and highlights adjust to match |

<details>
<summary><b>🛠 HTTP API</b> (for scripts, shortcuts and home automation)</summary>

| Endpoint | Example | Description |
|---|---|---|
| `/state` | `/state` | JSON: mode, status, next meeting, RPS score |
| `/do` | `/do?a=party` | Play a reaction (`like`, `love`, `rainbow`, … `wave`) |
| `/status` | `/status?text=Lunch&hex=ffb000` | Show a status message |
| `/mode` | `/mode?m=eye` | `eye` or `status` |
| `/color` | `/color?hex=00e5ff` | Eye colour |
| `/look` | `/look?x=0.5&y=-0.3` · `/look?end=1` | Point the eyes (−1…1) |
| `/pet` | `/pet?a=hold` · `/pet?a=tap` | Pet / tap |
| `/rps` | `/rps?p=0` · `/rps?reset=1` | 0 rock, 1 paper, 2 scissors |
| `/cal` | `/cal?a=show` · `/cal?a=refresh` | Calendar screen / refresh |

Example, from an Android shortcut or a laptop:
```bash
curl "http://192.168.x.x/status?text=Deep%20work%20till%204&hex=ff4696"
```
</details>

---

## 📦 Case (no 3D printer needed)

Mochi fits in a small **cardboard puck**:
- a **64 mm** front disc with a **33 mm** window for the display
- a back disc with a notch for the USB-C port
- a **205 × 40 mm** strip wrapped around as the wall
- a small wedge stand to tilt it towards you

Paint it, wrap it in washi tape, or cover it in felt. The TTP223 pad works through thin cardboard, so tape it inside the top for "pat on the head" petting.

---

## 🧯 Troubleshooting

| Problem | Fix |
|---|---|
| `Unable to verify flash chip connection` / `chip stopped responding` | Update the **esp32 core to 3.x**. Use Flash Mode **DIO**, try another cable or port (no hubs), and unplug the display's VCC during upload |
| `Port doesn't exist` / no port | Hold **BOOT**, tap **RESET**, release **BOOT**, then upload. Use a *data* USB cable |
| `WebServer.h: No such file` | Wrong board. Select **ESP32C3 Dev Module** |
| `ArduinoJson.h: No such file` / `JsonDocument` error | Install **ArduinoJson v7** by Benoit Blanchon |
| Screen stays black or shows a grey glow | Check the 7 wires against the table. VCC must go to **3V3** |
| Dashboard won't open | Phone and Mochi must be on the same network. Type `http://`, and turn off mobile data |
| Taps feel slow | Move closer. The SuperMini antenna is weak, so the sketch lowers transmit power to keep the connection stable |
| Calendar shows `Calendar error` | Use the `/exec` URL with the right `?key=`, and deploy a **new version** after edits |
| `Sketch too big` | **Partition Scheme → Huge APP (3MB No OTA)** |

---

## 🗺️ Roadmap

- [ ] MPU6050: shake it to make it dizzy, tilt it and the eyes look that way
- [ ] Presence sensor: wakes up when you sit down
- [ ] Microphone: reacts to claps
- [ ] Battery percentage on screen
- [ ] Weather mood (rain eyes when it's raining outside)

---

## 🗂️ Project structure

```
mochi/
├── mochi/
│   └── mochi.ino          # the whole firmware + dashboard
├── apps-script/
│   └── Code.gs            # Google Calendar feed
├── docs/
│   └── mochi-hero.gif     # photos & demo clips
├── LICENSE
└── README.md
```

---

## 🙏 Credits

- Eye style inspired by the [FluxGarage RoboEyes](https://github.com/FluxGarage/RoboEyes) look
- Graphics: [Adafruit GFX](https://github.com/adafruit/Adafruit-GFX-Library) + [Adafruit GC9A01A](https://github.com/adafruit/Adafruit_GC9A01A)
- JSON parsing: [ArduinoJson](https://arduinojson.org)

---

<div align="center">

Made with ☕ and a lot of re-uploads by **[Rohan Chaudhary](https://rohanchaudhary.vercel.app)**

If Mochi made you smile, give it a ⭐

</div>
