<h1 align="center">Kamstrup IR Gateway</h1>

<p align="center">
Åben, lokal ESPHome-firmware (ESP-IDF) til aflæsning af <b>Kamstrup Multical 21</b> vandmålere via det optiske IR-øje (KMP – uden krypteringsnøgle).<br>
Bygget som direkte erstatning på bl.a. <i>smartgateways.nl Kamst-IR</i>-boksen (ESP32) eller dit eget ESP32 + IR-læsehoved – helt uden sky og med indbygget dansk web-UI.
</p>

<p align="center">
<a href="#hvad-kan-den">Hvad kan den</a> ·
<a href="#installation">Installation</a> ·
<a href="#home-assistant--mqtt">Home Assistant & MQTT</a> ·
<a href="#english">English</a>
</p>

---

## Hvad kan den

- **Drop-in udskiftning uden tab af historik:** Sender til de samme MQTT-emner (`<præfiks>/reading/<navn>` og `<præfiks>/smart_gateways/*`) og samme skrivebeskyttede JSON REST-API (`/kamst-ir/api/read`), så eksisterende Home Assistant-sensorer fortsætter uændret.
- **Finder selv IR-øjets GPIO-ben:** Har standardben (`TX GPIO15`, `RX GPIO18`, `1200 baud 8N2`) klar fra start og kan automatisk afsøge ESP32-benene fra web-siden, hvis dit IR-hoved sidder på andre ben.
- **Aktiv dekodning af måleralarmer (reg. `99`):** Dekoder Multical 21's alarm-bitmaske i klartekst både i web-UI og på MQTT:
  - `DRY` – Tør måler (luft i målerøret)
  - `REVERSE` – Baglæns vandstrøm
  - `LEAK` – Lækage (vandet har ikke stået stille i mindst 1 sammenhængende time de seneste 24 timer, fx løbende toilet)
  - `BURST` – Rørsprængning (usædvanligt højt flow i over 30 minutter)
- **Beskyttelse mod fejlaflæsninger:** Monoton- og spring-værn afviser nul-værdier, faldende tællere og urealistiske engangsspring, så Home Assistants energi-/vandstatistik aldrig ødelægges af en skæv IR-aflæsning.
- **Indbygget dansk web-UI (lyst/mørkt tema + mobil):**
  - **Oversigt:** Aktuel målerstand, dagens forbrug, flow lige nu, aktiv alarmstatus, **24-timers og 7-dages forbrugsgraf** (gemt i flash hen over genstart og OTA) samt alle målerregistre og værktøjer (*Aflæs nu*, *Find IR-øjet*, *Scan registre*, *Genstart*).
  - **Indstillinger (gemmes i flash):** Skift MQTT-server/port/login/emne-præfiks, Home Assistant MQTT discovery, WiFi-netværk, fast IP (med automatisk 5-minutters DHCP-fallback), NTP-tidsserver, aflæsningsinterval (standard 15 min for at skåne målerens batteri), login-kode og direkte **`.ota.bin` firmware-upload** fra browseren.
  - **Sikkerhed & adgang:** SHA-256-saltet login med 60 sekunders spærring efter 5 fejlede forsøg og sessions-hukommelse på op til 4 enheder i 30 dage.

## Aflæste KMP-registre (Multical 21)

Alle 16 registre hentes samlet i kun 2 KMP-pakker pr. aflæsning for at skåne vandmålerens batteri:

| Register | MQTT-nøgle | Beskrivelse | Enhed |
|---:|---|---|---|
| `68` | `volume` | Målerstand (kumuleret volumen) | `m³` |
| `74` | `flow` | Aktuelt flow | `L/h` |
| `99` | `leak_burst` / `alarms` | Aktive alarmer (rå bitmaske + klartekst `OK`/`DRY`/`REVERSE`/`LEAK`/`BURST`) | – |
| `1004` | `hourcounter` | Driftstimer | `h` |
| `292` | `water_temp` | Vandtemperatur lige nu | `°C` |
| `293` / `294` | `water_temp_min_m` / `water_temp_max_m` | Månedens laveste / højeste vandtemperatur | `°C` |
| `299` | `meter_temp` | Målertemperatur (omgivelse) lige nu | `°C` |
| `300` / `301` | `meter_temp_min_m` / `meter_temp_max_m` | Månedens laveste / højeste målertemperatur | `°C` |
| `139` / `138` | `maxflow_m` / `maxflowdate_m` | Månedens største flow og dato (`ÅÅMMDD`) | `L/h` |
| `141` / `140` | `minflow_m` / `minflowdate_m` | Månedens mindste flow og dato (`ÅÅMMDD`) | `L/h` |
| `113` | `infoevent` | Info-hændelser (antal gennem målerens levetid) | – |
| `1003` | `device_date` | Målerens interne dato (`ÅÅMMDD`) | – |

---

## Installation

> **Vigtigt før første flash af en kommerciel boks:** Tag altid en fuld 4 MB backup af den originale flash med `esptool.py --port /dev/ttyUSB0 read_flash 0x0 0x400000 original-flash.bin`, før du overskriver den. Den originale licens og evt. gemt WiFi-kode i NVS ligger på chippen, så du altid kan lægge originalen tilbage.

### Mulighed A: Færdigbygget image fra Releases (uden ESPHome)

1. Hent `kamstrup-ir-1.3.0-beta.1.factory.bin` under **Releases** og flash den via USB fra `0x0`:
   ```bash
   esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 kamstrup-ir-1.3.0-beta.1.factory.bin
   ```
2. Forbind til WiFi-netværket **`Kamstrup-IR opsaetning`** (kode: `kamstrup1234`) og åbn `http://192.168.4.1`.
3. Log ind med standardkoden **`kamstrup`**, gå til **Indstillinger**, og gem dit eget WiFi, din MQTT-server og en ny adgangskode til siden.
4. Fremtidige opdateringer uploades direkte under **Indstillinger → Firmware** med `.ota.bin`-filen.

### Mulighed B: Byg selv med ESPHome

1. Kopiér `secrets.yaml.example` til `secrets.yaml` og udfyld WiFi-, MQTT-, web- og OTA-koder.
2. Kompiler med ESPHome (ESP-IDF):
   ```bash
   docker run --rm -v "$PWD":/config esphome/esphome:stable compile kamstrup-ir.yaml
   ```

---

## Home Assistant & MQTT

Du kan enten slå **Home Assistant discovery** til direkte på fanen *Indstillinger* i web-UI'et, eller beholde discovery slået fra og bruge en fast MQTT-pakke i Home Assistant (se [`examples/homeassistant_mqtt_package.yaml`](examples/homeassistant_mqtt_package.yaml)).

Åben JSON-aflæsning uden login findes på:
```text
GET http://<gateway-ip>/kamst-ir/api/read
```

---

## English

**Kamstrup IR Gateway** is an open, local ESPHome (ESP-IDF) firmware for reading **Kamstrup Multical 21** ultrasonic water meters through the optical infrared eye using KMP (no encryption key required). It works on ESP32-based optical readers (including the *smartgateways.nl Kamst-IR* box) as well as custom ESP32 + optical IR head builds.

### Highlights
- **Drop-in MQTT & REST compatibility:** Publishes to `<prefix>/reading/<key>` and `<prefix>/smart_gateways/*` and serves `/kamst-ir/api/read`.
- **Automatic IR pin search:** Ships with `TX=GPIO15` / `RX=GPIO18` (`1200 baud 8N2`) and can scan candidate pins automatically from the web UI.
- **Plain-text meter alarms:** Decodes Multical 21 register `99` (`DRY`, `REVERSE`, `LEAK`, `BURST`) in the UI, REST API, and MQTT (`<prefix>/reading/alarms`).
- **24-hour & 7-day bar chart + full runtime settings in flash:** Configure WiFi, static IP (with automatic DHCP fallback), MQTT, Home Assistant discovery, NTP, readout interval, password, and `.ota.bin` firmware updates directly from the built-in web UI.

## License

MIT – see [LICENSE](LICENSE).
