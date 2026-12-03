# infoclock32

[![CI](https://github.com/bartoszbielawski/infoclock32/actions/workflows/ci.yml/badge.svg)](https://github.com/bartoszbielawski/infoclock32/actions/workflows/ci.yml)
[![Serial setup](https://img.shields.io/badge/setup-over%20USB-orange)](https://bartoszbielawski.github.io/infoclock32/)

An ESP32 LED matrix info display — scrolling clock, weather, LHC beam status, temperature, custom messages, and more.

> **Set up a clock in the browser:** plug it in over USB and open the **[serial setup page](https://bartoszbielawski.github.io/infoclock32/)** (Chrome or Edge on a desktop). Scan for and save the Wi-Fi network, change the common settings, look up any of the config keys in a searchable list, and reboot — no app, no setup access point needed. Details: [Setup over USB](#setup-over-usb).

## Hardware

- **Microcontroller**: ESP32 family (see supported targets below)
- **Display**: 8× MAX7219 8×8 LED matrix modules (64×8 pixels), cascaded via SPI
- **WiFi**: Built-in; auto-config via captive portal on first boot
- **Storage**: LittleFS (`/config.txt` for persistent settings)
- **Logging**: Serial UART (1 Mbaud), optional UDP syslog, in-memory ring buffer

### Pin assignments

Pins are board-specific and defined in `include/pins.hpp`.

| Board | SDA | SCL | SPI CS | SPI SCK | SPI MOSI |
|-------|-----|-----|--------|---------|----------|
| ESP32-C3 | GPIO 1 | GPIO 0 | GPIO 7 | GPIO 4 | GPIO 6 |
| ESP32-S2 | GPIO 8 | GPIO 9 | GPIO 5 | GPIO 36 | GPIO 35 |
| ESP32-S3 | GPIO 8 | GPIO 9 | GPIO 5 | GPIO 12 | GPIO 11 |
| ESP32 (original) | GPIO 21 | GPIO 22 | GPIO 5 | GPIO 18 | GPIO 23 |

## Features

| Feature | Config key(s) |
|---------|--------------|
| Clock + date display (bottom-right pixel blinks while WiFi is down) | `language` (`en`/`fr`/`pl`/`it`/`es`/`pt`/`de`), `timezone`, `clock_style` |
| Weather forecast (Open-Meteo, no key; or OpenWeatherMap) | `enable_weather`, `weather_provider`, `weather_<id>_lat`/`_lon`/`_city_id`/`_name` (up to 4 locations, shown in turn), `weather_api_key`, `weather_interval_min`, `weather_wind` (condition icon prepended to the scroll, current wind optionally appended; `weather_<id>_temp`/`_desc`/`_id`/`_wind`/`_wind_dir` placeholders, plus the deprecated unprefixed `weather_temp`/`weather_desc`/`weather_id` for the first location) |
| LHC beam status (CERN) | `enable_lhc` |
| Sensors (multiple drivers) | `sensors`, `sensor_interval`, `temp_offset`, `humidity_offset`, `pressure_offset`, `co2_offset`, `sensor_display`, `sensor_readout_interval`, `sensor_hold_s` |
| Custom scrolling messages | `message_<name>_*`, `msg_interval` |
| Night mode (auto-dim) | `night_start`, `night_end`, `night_brightness` |
| Auto-brightness (VEML7700 light sensor) | `auto_brightness`, `ab_lux_max`, `ab_gamma`, `ab_min`, `ab_max`, `ab_tau_s`, `ab_pause_s` |
| MQTT integration (incl. Home Assistant auto-discovery) | `enable_mqtt`, `enable_mqtt_discovery`, `mqtt_server`, `mqtt_client_id`, … |
| Restaurant menu (CERN Novae) | `enable_resto`, `novae_codes`, `resto_restaurants`, `resto_start_hour`, `resto_end_hour` |
| Sunrise/sunset widget (offline math) | `enable_sun`, `sun_lat`, `sun_lon`, `sun_interval_min` |
| Game of Life idle animation | `enable_life`, `life_interval_s`, `life_burst_s`, `life_min_hold_s`, `life_seed_display`, `life_fuel_pct` |
| Wipe transition between display hand-offs | `wipe_interval` (0 = off) |
| OTA firmware update (wireless) | `ota_password` (disabled if unset) |
| HTTP firmware upload | Web UI → `/update` |
| Web configuration editor | Web UI → `/edit` |
| Settings backup / restore | Web UI → `/edit` → *Download backup* (`/config/download`) / *Load from file* |
| Setup over USB (Wi-Fi, settings, key reference) | [serial setup page](https://bartoszbielawski.github.io/infoclock32/) |

## Building & Flashing

**Requirements:** PlatformIO CLI, Python 3.7+

```bash
# Build (defaults to esp32-c3-devkitm-1 if platformio.local.ini sets it)
pio run

# Build for a specific target
pio run -e esp32dev

# Flash firmware
pio run -e esp32dev -t upload

# Upload filesystem (config + web assets)
pio run -e esp32dev -t uploadfs

# Serial monitor
pio device monitor -b 1000000
```

**Supported targets:** `esp32dev`, `esp32-c3-devkitm-1`, `esp32-s2-saola-1`, `esp32-s3-devkitc-1`

### Releases & CI

GitHub Actions builds all four targets on every push to `main` and on PRs; the `firmware-<env>` binaries are attached as artifacts to each run, and host-side tests run in CI as well. Pushing a `v*` tag (e.g. `git tag v1.0 && git push origin v1.0`) additionally publishes a [GitHub Release](https://github.com/bartoszbielawski/infoclock32/releases) with named, flashable `.bin` files for every target.

### Flashing prebuilt binaries

Each target ships two files:

- `*-merged.bin` (`firmware-merged.bin` in CI artifacts): bootloader + partition table + app in one image. Flash it at offset `0x0` with a web flasher such as [espboards.dev](https://www.espboards.dev/tools/program/). Use it for the first flash of a blank device and whenever the release notes say the partition layout changed.
- `*.bin` (`firmware.bin`): the app image only. Use it for OTA updates, including the web UI `/update` page. Flashing it alone at `0x0` will not boot.

The `/update` page accepts the plain `.bin` only and refuses `-merged.bin`, since OTA can only replace the app. Pick the file for your board; only the ESP32-C3 merged image has been verified on hardware.

The merged image does not contain the filesystem, so `/config.txt` survives a reflash unless the partition layout moved.

### OTA flashing

Set `ota_password` in config, then create `platformio.local.ini`:

```ini
[env:esp32-c3-devkitm-1]
upload_protocol = espota
upload_port = infoclock32.local
```

The first flash must always be wired.

### Remote reflashing

A device already on the network can be updated without a cable, using a `.bin` for the right target from [Releases](https://github.com/bartoszbielawski/infoclock32/releases) (e.g. `infoclock32-v0.1.0-esp32-c3-devkitm-1.bin` for an ESP32-C3):

- **Web upload** (any build with the `/update` page) — browse to `http://<device>/update` and upload the file, or script it:

  ```bash
  curl -u ":<web_password>" \
       -F "firmware=@infoclock32-v0.1.0-esp32-c3-devkitm-1.bin" \
       http://infoclock32.local/update
  ```

  Omit `-u` when `web_password` is empty. The device reboots itself on success.

- **ArduinoOTA** (if `ota_password` is set) — `pio run -e esp32-c3-devkitm-1 -t upload` with the `platformio.local.ini` from the OTA section above.

If the running firmware has neither the `/update` page nor `ota_password` configured, there is no remote path — flash it once wired, after which both methods are available (they are part of the current firmware). `uploadfs` is not possible remotely; the filesystem keeps its existing `/config.txt` across OTA updates.

## Configuration

### First boot

On a freshly flashed device LittleFS is empty — all settings use defaults until the user saves via `/edit` or MQTT `/config` (both write `/config.txt`, so a change survives a reboot). One `key=value` line may be at most 127 characters: a longer value is refused with a log line instead of being stored and silently dropped at the next boot.

Connection is handled by [WiFiManager](https://github.com/tzapu/WiFiManager). On boot, `wifi_ssid`/`wifi_password` from config are tried first (without touching the stored cache); if they fail, the setup portal AP `<hostname>-setup` (default: `infoclock32-setup`) opens at `192.168.4.1` for `wifi_portal_timeout_s` seconds (default 180), then the device boots offline — a background monitor keeps retrying and reconnects whenever the network returns. Reboot the device to reopen the setup portal. All three editors — the `/wifi` web page, `/edit`, and the setup portal (its save is mirrored back into config) — write the same config keys, so the file always matches what the device uses. With `wifi_ssid` blank, a previously provisioned portal pair still connects first (useful after a filesystem reflash).

### Setup over USB

**[Serial setup page](https://bartoszbielawski.github.io/infoclock32/)** (Chrome or Edge on a desktop, Web Serial API): plug the clock in, click Connect, then scan for and save the Wi-Fi network, edit the common settings or any config key, and reboot. Nothing leaves the browser except the USB serial port. The same page is in the repo as [`tools/serial_setup.html`](tools/serial_setup.html) and also works opened from disk.

It drives the serial console (1 Mbaud; the USB port on C3/S3 ignores the baud rate), which can also be used from any terminal: `set key=value` (saved at once), `get key`, `wifi_scan`, `wifi_forget`, `reboot`, `help`.

### Web UI

Access at `http://<device-ip>/` or `http://<hostname>.local/`

| Route | Auth | Description |
|-------|------|-------------|
| `GET /` | ✓ | Dashboard: status + quick controls (push, brightness, reboot) |
| `GET /status` | ✓ | Full system info (IP, heap, uptime, tasks), auto-refresh |
| `GET /log` | ✓ | Live log viewer (40 entries, newest first, auto-refresh 5 s) |
| `GET /log/entries` | ✓ | Log JSON feed (`?since=<seq>` delta polling) |
| `GET /edit` · `POST /edit` | ✓ | Edit `/config.txt`; reloads DataStore on save. *Download backup* / *Load from file* back up and restore the whole file |
| `GET /config/download` | ✓ | `/config.txt` as a file (`<hostname>-config-YYYY-MM-DD.txt`), passwords and keys included; restore it with *Load from file* on `/edit` |
| `GET /actions` · `POST /actions` | ✓ | Push message, brightness, night mode, clock style, sensor display, timezone, hostname, web password, display reset, reboot |
| `GET /messages` · `POST /messages` | ✓ | Custom message slot editor (text, date window, countdown) |
| `GET /wifi` · `POST /wifi` | ✓ | Network scan + credentials; writes `wifi_ssid`/`wifi_password`, then suggests reboot |
| `GET /update` · `POST /update` | ✓ | HTTP firmware upload (.bin) |
| `POST /reboot` | ✓ | Restart device |
| `GET /api/status` | ✓ | JSON status (uptime, heap, RSSI, MQTT, display diagnostics) |
| `GET /api/history` | ✓ | JSON of the last 24 h of sensor readings (`t`, `temp`, `rh`, `hpa`, `co2` arrays, `null` = no value); drawn as the "Last 24 h" chart on the dashboard |
| `GET /api/runtime` | ✓ | JSON RuntimeStore snapshot |
| `GET /metrics` | — | Prometheus scrape endpoint (system gauges + numeric RuntimeStore values) |
| `GET /frame` | ✓ | Matrix framebuffer as ASCII art (diagnostic) |
| `GET /push` · `POST /push` | — | JSON message push: `?msg=Hello&speed=<ms>` (10–500). Answers at once with `{"ok":true,"queued":true}`; the message scrolls when the display is free (up to 4 waiting, in order). 503 "push queue full", or "status active" while a timed status is showing |

Auth: HTTP Basic with any username and the `web_password` config value. Leave `web_password` empty to disable auth entirely. While it is set, every page and JSON endpoint needs credentials — including `/` and `/status`, which show the SSID, IP, hostname, MQTT broker and the task/stack table. Two routes stay open on purpose: `/push`, so scripts and automations can post messages without credentials, and `/metrics`, which carries only non-sensitive system gauges, never config keys or secrets. The password is capped at 32 characters: a longer one cannot be carried by the browser's Basic-auth header.

**Security notes.** The web server speaks plain HTTP: Basic Auth only encodes the password, so anyone who can sniff the network can read it. It is meant for a trusted home LAN. Do not expose the device to the Internet; if you need remote access, put it behind a VPN or a TLS-terminating reverse proxy. A fresh device has no `web_password` (every route is open) and no `push_token` (anyone on the network can post to `/push`), so set both under **Actions** or in `/edit` after the first boot. The new password applies immediately, without a reboot.

### Prometheus monitoring

`GET /metrics` serves the [Prometheus text format](https://prometheus.io/docs/instrumenting/exposition/) (unauthenticated). Fixed system metrics: `infoclock_build_info` (version/chip labels), `infoclock_uptime_seconds`, `infoclock_heap_free_bytes`, `infoclock_heap_min_free_bytes`, `infoclock_wifi_rssi_dbm`, `infoclock_mqtt_connected` (only when `mqtt_server` is set), and display diagnostics (`infoclock_display_drops_total`, `infoclock_display_force_handovers_total`, `infoclock_display_queue_depth`). Additionally, every numeric RuntimeStore value is exposed automatically as `infoclock_<key>` (e.g. `infoclock_temp_c`, `infoclock_temp_hpa`, `infoclock_temp_rh`, `infoclock_weather_id`, `infoclock_display_brightness`) — a value counts as numeric if it parses fully, optionally followed by `°C`.

Scrape config on the Prometheus side:

```yaml
scrape_configs:
  - job_name: infoclock32
    scrape_interval: 30s
    static_configs:
      - targets: ['infoclock32.local']   # or the device IP
```

### Config file

`/config.txt` is a `key=value` file on LittleFS. Lines starting with `#` are comments. A fully-commented example is included in `data/config.txt` and uploaded with `uploadfs`.

Key config keys (a searchable version of these tables, where a click on a key reads or sets it on a connected clock, is on the [serial setup page](https://bartoszbielawski.github.io/infoclock32/)):

| Key | Default | Description |
|-----|---------|-------------|
| `wifi_ssid` / `wifi_password` | — | WiFi credentials |
| `wifi_portal_timeout_s` | `180` | seconds the setup portal stays open at boot (30–600) |
| `wifi_ap_after_s` | `60` | Seconds offline before the fallback `<hostname>-setup` AP starts (web UI at `192.168.4.1/wifi`); `0` disables; the AP closes on reconnect |
| `wifi_tx_dbm` | unset | Cap Wi-Fi TX power in dBm (e.g. `8.5`); fixes ESP32-C3 boards whose setup AP is visible but refuses phones |
| `show_ip_on_boot` | `1` | `1` = after connecting (boot and every reconnect), scroll `SSID  IP  hostname.local` once |
| `hostname` | `infoclock32` | DHCP name, mDNS `.local`, AP portal name |
| `brightness` | `7` | Display intensity 0–15 |
| `timezone` | `UTC0` | POSIX TZ string (e.g. `CET-1CEST,M3.5.0,M10.5.0/3`) |
| `language` | `en` | Language of firmware-generated LED text (day names, sunrise/sunset, reboot and WiFi-setup messages) and of the weather description: `en`, `fr`, `pl`, `it`, `es`, `pt`, `de`. Text is ASCII-folded for the matrix font; the web UI stays English; the restaurant menu has only `en`/`fr` |
| `clock_style` | `hhmmss` | Time face: `hhmmss` (ticking seconds), `hhmm` (blinking colon), `sweep` (hh:mm + seconds bar), `thick` (thick 6x8 digit font), `bcd` (binary dots); re-read every clock round |
| `night_start` / `night_end` | — | Night mode window (HH:MM); blank to disable |
| `night_brightness` | `1` | Intensity during night hours. A brightness change made at night (MQTT, `/actions`) is temporary and does not touch `brightness` |
| `auto_brightness` | `0` | `1` = follow the room's light (needs `veml7700` in `sensors`). While a light reading is fresh it replaces the night-mode schedule; if the sensor stops reporting for 3 minutes the schedule takes over again |
| `ab_lux_max` | `1000` | Lux that maps to full brightness. Lower = brighter display at a given light level |
| `ab_gamma` | `0.5` | Curve steepness: `level = (lux / ab_lux_max)^gamma × 16 − 0.5` (0.5 ≈ square root, matches the eye) |
| `ab_min` / `ab_max` | `0` / `15` | Level limits for auto-brightness |
| `ab_tau_s` | `10` | Smoothing time constant (s); the level also moves one step per second, with a dead band of 0.7 levels against flicker |
| `ab_pause_s` | `600` | A manual brightness change (MQTT, `/actions`) pauses auto-brightness for this many seconds |
| `web_password` | — | HTTP Basic Auth password, at most 32 characters (blank = open) |
| `ota_password` | — | ArduinoOTA password; blank disables OTA entirely |
| `syslog_server` | — | UDP syslog destination, port 514. A literal IP needs no lookup; a hostname is resolved once and retried at most once a minute, so a broken DNS server cannot stall the log (and the watchdog with it) |
| `weather_provider` | `auto` | Which backend the locations use: `auto` (OpenWeatherMap when the location has a city ID and `weather_api_key` is set, otherwise Open-Meteo when it has coordinates), `owm`, or `open-meteo`. The weather task only starts at boot when at least one location is usable |
| `weather_<id>_lat` / `weather_<id>_lon` | — | Open-Meteo location (free, no API key, plain HTTP so no TLS heap cost) of one named location. `<id>` is lowercase letters and digits, e.g. `geneva`. Up to 4 locations are shown in turn, in alphabetical order of their ids |
| `weather_<id>_city_id` | — | OpenWeatherMap city ID of that location (needs `weather_api_key`) |
| `weather_<id>_name` | *(empty)* | Label in front of the scroll, e.g. `Geneva`. Default: the city name OpenWeatherMap reports, or the id for Open-Meteo |
| `weather_<id>_provider` | *(empty)* | `owm` or `open-meteo`: overrides `weather_provider` for this location, so one place can use each backend |
| `weather_api_key` | — | OpenWeatherMap API key, shared by all locations |
| `weather_interval_min` | `30` | Minutes between weather fetches of every location (10–1440); failed fetches retry with 1, 2, 4… min backoff (max 10 min) |
| `weather_wind` | `0` | `1` appends the current wind to every location's scroll, e.g. `wind: 9.0m/s NNE` (m/s, 16-point compass; the direction is left out below 0.3 m/s). The `weather_<id>_wind` and `weather_<id>_wind_dir` placeholders are filled either way |
| `weather_lat` / `weather_lon` / `weather_city_id` / `weather_name` | `sun_lat` / `sun_lon` | The single-location form, used only while no `weather_<id>_*` location exists (coordinates fall back to the sunrise location). Ignored, and flagged in the web UI, once a named location is configured |
| `ow_api_key` / `ow_city_id` / `ow_interval_min` | — | **Deprecated**, removed in 0.9.0: still read as a fallback for `weather_api_key`, `weather_city_id` and `weather_interval_min` |
| `config_warn_interval_min` | `60` | Minutes between "Check your config" scrolls while the config uses deprecated keys (`0` = off). The web UI home and config pages list them too |
| `mqtt_server` / `mqtt_client_id` | — | MQTT broker and client ID. The ID is also the topic prefix and the subscription filter, so only `A-Z a-z 0-9 - _` are kept (up to 32 characters) |
| `mqtt_user` / `mqtt_password` | — | MQTT credentials |
| `enable_mqtt_discovery` | `1` | Publish Home Assistant discovery configs on connect (requires `enable_mqtt`) |
| `push_token` | *(empty)* | When set, `/push` requires `?token=<value>`; empty keeps `/push` open |
| `tls_verify` | `1` | Verifies HTTPS servers (weather, LHC, menu) against the built-in Mozilla root CAs (`certs/`). `0` disables verification, which lets anyone on the path read the API keys in the request and forge the replies the clock shows; the choice is reported at boot |
| `mqtt_config_writes` | `1` | `0` ignores MQTT `<client>/config` writes entirely |
| `sensors` | `auto` | Comma-separated list of sensor drivers, each polled every `sensor_interval` (max 4; the light sensor is not counted, see below) |
| `bmp280_addr` / `bme280_addr` / `sht31_addr` | `0x76` / `0x76` / `0x44` | I2C address of that sensor (see Sensors) |
| `ds18b20_pin` / `ds18b20_pullup` | `4` / `0` | DS18B20 1-Wire data GPIO; `1` enables the weak internal pull-up (an external 4.7 kΩ is still recommended) |
| `ds18b20_slope` / `ds18b20_offset` | `1` / `0` | DS18B20 calibration: T = slope × reading + offset |
| `sensor_interval` | `300` | Poll interval in seconds; every sensor is read once per interval, however many there are (the shipped `data/config.txt` pins `30`) |
| `temp_offset` | `0` | Temperature correction in °C added to readings |
| `humidity_offset` | `0` | Humidity correction in %RH added to readings |
| `pressure_offset` | `0` | Pressure correction in hPa added to readings |
| `co2_offset` | `0` | CO2 correction in ppm added to readings |
| `sensor_display` | `auto` | Ordered comma list of what scrolls: `temp`, `humidity`, `pressure`, `co2`, or `auto` for everything the attached sensors provide (in that order; mixes with items, e.g. `pressure,auto`); empty = never scroll (placeholders still update) |
| `sensor_readout_interval` | `0` | Seconds between scrolls, decoupled from `sensor_interval`; `0` = after every poll wake |
| `history_step_min` | `5` | Minutes per sample in the 24 h dashboard chart (1–60; 288 samples kept, ~3.4 KB of RAM, so steps under 5 min cover less than 24 h) |
| `sensor_hold_s` | `0` | Seconds each reading stays centered on screen (0 = quick ~2 s flash); wider readouts (pressure with trend icon) scroll past first, then park |
| `msg_interval` | `60` | Custom message cycle interval (seconds) |
| `message_<name>_text` | — | Custom message text; `<name>` is any slot name (see Custom messages) |
| `message_<name>_start` / `message_<name>_end` | — | Date window `YYYY-MM-DD` in which the message is shown |
| `message_<name>_countdown` | — | Target date `YYYY-MM-DD`: `{}` in the text becomes the day count |
| `sun_lat` / `sun_lon` | — | WGS84 position for the sunrise/sunset widget (blank = task not started) |
| `sun_interval_min` | `30` | How often the sun line scrolls (minutes, 5–720) |
| `display_min_hold_s` | `10` | Seconds a long hold (scroll, Life burst) keeps the display before the clock may preempt it (0 = yield at once) |
| `life_interval_s` / `life_burst_s` | `300` / `30` | Game of Life: pause between bursts (30–3600) / burst length (5–120, seconds) |
| `life_min_hold_s` | `display_min_hold_s` | Game of Life: per-burst override of the minimum display slice |
| `life_seed_display` | `1` | Game of Life: seed each new board from whatever is on the matrix (clock, last message); `0` = random soup |
| `life_fuel_pct` | `18` | Game of Life: random cells added around an image seed so thin strokes survive (0-50) |
| `wipe_interval` | `10` | Minutes between decorative wipe transitions on display hand-off; `0` disables |
| `spi_sck` / `spi_mosi` / `spi_cs` | board defaults | Override the matrix SPI pins from `pins.hpp` |
| `i2c_sda` / `i2c_scl` | board defaults | Override the I2C pins from `pins.hpp` |
| `resto_restaurants` | `3` | Comma-separated Novae restaurant numbers (1–3). Unknown numbers are ignored and duplicates collapse: each entry is one ~55 KB TLS fetch on the shared HTTP line |
| `novae_codes` | `CER103` | Novae API group code used for the menu fetches |
| `resto_start_hour` / `resto_end_hour` | `9` / `14` | Hours between which the menu is fetched and displayed (end exclusive; window wraps midnight) |
| `resto_scroll_ms` | `20` | Menu scroll speed, ms per step (10–100, higher = slower); each dish gets a display slice sized to finish its scroll (max 30 s), so the clock no longer cuts a long one |
| `resto_test_date` | — | `YYYY-MM-DD` override for menu fetches; also bypasses the display window (testing) |
| `enable_weather` / `enable_mqtt` / `enable_resto` / `enable_sun` | `1` | Enable/disable individual tasks |
| `enable_lhc` | `1` | LHC beam status and operator comment from CERN's public LHC Page 1 (webfd.app.cern.ch), polled every 60 s |
| `log_display` | `0` | `1` also keeps the display tasks' per-frame lines (`DISP`) in `/log` and syslog; they always go to Serial |
| `enable_life` | `0` | Game of Life idle animation (off by default) |

## Sensors

Set `sensors` in config to a **comma-separated list** of supported drivers (max 4; the VEML7700 light sensor runs on its own 2 s timer and is not counted; duplicates removed). **Every sensor is read once per `sensor_interval`**: slow conversions (DS18B20, about 750 ms) are started together and collected a second later, so several sensors don't add up to a slower refresh:

| Value | Sensor | Interface | Extra keys |
|-------|--------|-----------|------------|
| `bmp180` | BMP180 | I2C 0x77 (fixed) | — |
| `bmp280` | BMP280 | I2C | `bmp280_addr` (default `0x76`) |
| `bme280` | BME280 | I2C | `bme280_addr` (default `0x76`) |
| `sht31` | SHT31 | I2C | `sht31_addr` (default `0x44`) |
| `aht10` / `aht20` | AHT10 / AHT20 | I2C 0x38 (fixed) | — |
| `ds18b20` | DS18B20 | 1-Wire | `ds18b20_pin` (default `4`); optional calibration `ds18b20_slope` / `ds18b20_offset`: T = slope × reading + offset (defaults `1` / `0`) |
| `scd4x` | SCD4x / SCD40 / SCD30 (Sensirion) | I2C 0x62 (fixed) | — (adds CO2) |
| `veml7700` | VEML7700 ambient light (Vishay) | I2C 0x10 (fixed) | — (lux only, no temperature; polled every 2 s on its own timer; drives `auto_brightness`, placeholder `{lux}`) |
| `auto` (default) | Whatever is found on the I2C bus | — | see Autodetection below |
| `stub` | None (disables the sensor task) | — | — |
| `sim`, `sim2`, ... | None (virtual) | — | `sim_temp`, `sim_humidity`, `sim_pressure`, `sim_co2`, `sim_lux`, `sim_no_temp`, `sim_poll_s`, `sim_drift`, `sim_fail_every`, `sim_fail_after`/`sim_fail_count`, `sim_begin_fail` (prefix = the type name) — for development and tests; see `include/sim_sensor.hpp` |

Auto-brightness example: `sensors=bme280,veml7700` with `auto_brightness=1`. Mount the VEML7700 where the LED matrix does not shine on it, otherwise the display's own light feeds back into the reading.

**Autodetection** (the default) — `sensors=auto` scans the I2C bus once at boot and uses what it finds (see the `autodetect:` lines in `/log`). It recognises SHT31 (0x44/0x45), AHT20 (0x38), BME280/BMP280/BMP180 (0x76/0x77, told apart by chip ID), SCD4x (0x62) and VEML7700 (0x10), at whichever of the possible addresses they answer. The result is ordered by accuracy (table `kAccuracy` in `include/i2c_detect.hpp`, typical datasheet figures): SHT31 ±0.2 °C / ±2 %RH, AHT20 ±0.3 / ±2, BME280 ±0.5 / ±3 %RH / ±1 hPa, BMP280 ±1 / ±1 hPa, BMP180, SCD4x last (its temperature reads high from self-heating), the light sensor after all. Since the first listed sensor owns each measurement, this gives you the most accurate temperature, humidity and pressure available; a host test checks that the one order is best-first for all three. Explicit `sensors=` lists keep the order you wrote.

**Boot I2C scan** — every boot, right after the bus is started, the firmware probes 0x08–0x77 and logs every device that answers (tag `I2C`, e.g. `0x38 AHT10/AHT20/FT6206`), including chips it has no driver for, so you can check wiring or identify an unknown board from `/log`. The addresses are also kept in the runtime value `i2c_devices` (`0x38,0x76`; usable as `{i2c_devices}`). `auto` can be mixed with explicit entries, e.g. `sensors=auto,ds18b20` (DS18B20 is 1-Wire and cannot be detected). Set `sensors=stub` to switch sensors off. An AHT10 shares the AHT20's address and is not told apart, so list `aht10` explicitly if you have one. Detection happens at boot only: reboot after attaching a sensor.

Examples: `sensors=bme280` (single) or `sensors=bme280,scd4x` (BME280 for temp/humidity/pressure, SCD4X for CO2, polled in turn).

**Consolidation** — all sensors write to the *same* RuntimeStore keys, the *first listed* sensor that provides a measurement owns it (a later sensor only fills in while the owner has gone stale): `temp_c` (string including `°C`, e.g. `22.5°C`, always one decimal place), `temp_hpa` (integer hPa), `temp_rh` (%), `temp_co2` (integer ppm). Use them in custom messages as `{temp_c}` placeholders. When two sensors report the same measurement (e.g. both a BME280 and an SCD4X report temperature) the one listed first in `sensors` is used, so put your preferred sensor first; the other still contributes the measurements the first lacks (e.g. CO2). A reading with no update for three intervals (at least 2 minutes) is dropped: its placeholder and MQTT state disappear and it stops scrolling until the sensor reports again. Sensors that fail to initialise are skipped, and `sensors=stub` (or nothing detected under `auto`) makes the sensor task exit. Per-measurement calibration is handled by the offset keys below.

**Offsets** — `temp_offset` (°C), `humidity_offset` (%RH), `pressure_offset` (hPa) and `co2_offset` (ppm) are added to each reading at write time (defaults 0). They apply in single- and multi-sensor setups alike. The barometric trend is computed from the *un-offset* pressure so a calibration offset doesn't shift the slope.

**What scrolls, and how** — `sensor_display` is an ordered comma list of `temp`, `humidity`, `pressure`, `co2` (e.g. `humidity,temp` shows humidity first). The default `auto` stands for all four in that order, so the display shows whatever the attached sensors measure with no configuration; `auto` can be mixed with items (`pressure,auto` = pressure first, then the rest). Saving the Sensor display card on `/actions` writes an explicit list. An item scrolls if **any** sensor in the list can provide it (capability is the union across sensors); items no sensor provides are skipped (with a one-time log line, except under `auto`). An empty list disables scrolling entirely while placeholders keep updating. `sensor_readout_interval` decouples display from polling: `0` scrolls after every poll wake, otherwise the readouts appear at most once per that many seconds — useful to poll fast (pressure trend) but scroll rarely. `sensor_hold_s` keeps each reading parked on the matrix instead of flashing for ~2 s. All these keys are re-read live, no reboot needed; the `/actions` page has a Sensor display card for them.

Sensors with pressure also get a **barometric trend**: the pressure readout on the display is prefixed with a trend arrow glyph (single/double up or down arrows, or → for steady), and RuntimeStore publishes `pressure_trend` (`rising fast`/`rising`/`steady`/`falling`/`falling fast`) and `pressure_rate` (hPa/hour). The trend is a least-squares slope over recent readings — it needs about 30 minutes of samples after boot before the arrow appears.

To add a new sensor, implement the `Sensor` interface in a new header and add an entry to `createSensorForType()` in `include/sensor_factory.hpp`, then add its type to the `sensors` list in config.

## Custom messages

Define named message slots in config:

```ini
# Always-on message
message_hello_text=Hello world!

# Date-windowed message
message_lunch_text=Lunch time!
message_lunch_start=2026-09-01
message_lunch_end=2026-09-30

# Countdown — shows "Conference in: 45d", "today!" on the day, then hides
message_event_text=Conference in
message_event_countdown=2026-09-01
```

Messages cycle every `msg_interval` seconds. Day counts are calendar days (local midnight to midnight). A countdown auto-hides from the day after its target unless `message_<name>_end` keeps it visible for count-ups (rendered as `+Nd`).

Placeholders are expanded at display time: `{}` inserts the countdown day count, and `{key}` inserts the first hit from RuntimeStore (sensor values, `weather_id`, `weather_desc`, `wdt_culprit`, …), then DeviceStore (`ip`, `hostname`, `ssid`, `heap`, `uptime`, `mac`, `rssi`, `version`, …), then DataStore config keys. Unknown keys are left as-is.

Push a one-off message via the `/` dashboard, `/push`, MQTT, or `/actions`.

## Timed status ("ON AIR")

One tap replaces the whole rotation (clock, weather, menus, sensors, messages) with fixed text, then returns to normal by itself. Long text scrolls instead of being truncated. Nothing is saved: a reboot or WiFi loss goes back to the normal rotation, and anything the other tasks prepared while the status was up is dropped, not shown afterwards.

- **Phone page:** open `http://<hostname>.local/s` (add it to the home screen or link a QR code). One big button per preset, a duration choice (preset default, 30 min, 1 h, 2 h, until end of hour), and Cancel.
- **HTTP:** `/status/set?preset=1` or `/status/set?text=ON%20AIR&minutes=60&cue=blink`, `/status/cancel`, `/status/info`. `minutes` is 1–720 or `eoh`. GET or POST. With `push_token` set, add `&token=<value>`.
- **MQTT:** `…/set_status` with `1` or `1,30` (preset, optional minutes) or `text;minutes;cue`; `…/clear_status` cancels.

There is no authentication beyond the optional `push_token`, and the traffic is plain HTTP: anyone who can reach the device can set or cancel a status. Set `push_token` if that matters.

Presets are config keys, `N` = 1…8; with none defined the built-ins are `ON AIR` (blinking border), `IN MEETING` (border) and `DO NOT DISTURB` (scrolls):

| Key | Default | Description |
|-----|---------|-------------|
| `status_<N>_text` | — | Text shown (ASCII, max 64 chars); a slot without text is unused |
| `status_<N>_cue` | `none` | `none`, `border`, `blink` (blinking border) or `invert` (whole frame inverts each second) |
| `status_<N>_minutes` | `60` | Duration in minutes (1–720) or `eoh` (until the end of the hour; needs a synced clock) |
| `status_<N>_time` | `0` | Show the time for 3 s every N minutes during the status (0 = never) |

## Restaurant menu (CERN Novae)

Fetches lunch (`midi`) menus from api.mynovae.ch for the configured restaurants and scrolls them between `resto_start_hour` and `resto_end_hour` (the window wraps midnight). Restaurant numbers map to Novae salepoints: `1` = R1, `2` = R2, `3` = R3. Dishes are deduplicated per restaurant and shown in the configured `language` (`fr` falls back to `en`; there is no Polish menu). Each dish takes the display on its own, so a long menu is never truncated by the clock's minimum-hold slice, and consecutive restaurants are separated by a pause so other tasks can display in between. Menus refresh hourly. `novae_codes` identifies your CERN group to the API (default `CER103`).

## Display messages on boot and reboot

- **Boot**: scrolls firmware version and reset reason (e.g. `v1.2.3 | rst: power on`, or `v1.2.3 | rst: wdt (MQTT)` after a watchdog restart)
- **Setup portal**: when booting into the captive portal, scrolls a hint to join `<hostname>-setup` and browse `192.168.4.1`
- **Date check**: after NTP sync, scrolls the current day, date, and time so the timezone config can be verified at a glance (skipped if time hasn't synced within 10 s)
- **Reboot**: scrolls `Rebooting` before the CPU restarts, regardless of trigger (web UI, MQTT, OTA)

## Display scheduling

Content tasks compete for the display through the `ResourceManager` request queue; the clock and user-initiated push messages (web `/push`, `/actions`, MQTT) queue on a **priority lane** and are always served ahead of queued sensor/status updates, so the clock can never be starved. Long holds (scrolls, Life bursts) keep the display for at least `display_min_hold_s` and then yield as soon as a priority request is waiting.

Each clock hold shows the date for 2 s, then the time for 5 s. If nothing else is queued, the time keeps ticking for up to 2 s more and the clock goes straight back to the date, so a stale time never sits frozen on the matrix. When another task is waiting, the clock releases at once and pauses 2 s before queuing again, giving that task an uncontended slot.

Two safety nets guard against wedged holders: web and MQTT interactive paths acquire the display with short timeouts and report "display busy" (HTTP 503) instead of blocking, and MQTT pushes that arrive while the display is busy are re-queued and retried. A holder that stops making progress for 30 s has the display force-handed over (counted and shown on `/status`).

Between hand-offs the display optionally plays a random wipe transition (`wipe_interval`, at most once per interval; skipped when a priority request is waiting).

## Watchdog

An always-on watchdog supervisor restarts the device if a task stops making progress. Each task heartbeats the supervisor once per loop iteration (registered with a per-task timeout in `TaskRegistry`); the supervisor itself is watched by the hardware task watchdog. Enforcement is **warn-once**: the first stale check for a task logs a `WDT` warning, the second consecutive one reboots the device. Tasks announce planned long waits (poll intervals, failure cooldowns) via grace extensions so normal operation never trips it, and the Game of Life burst broadcasts grace while it holds the display.

After a watchdog reboot the boot banner shows the culprit (e.g. `v1.2.3 | rst: wdt (MQTT)`), the event is logged (`SYS` tag), and `wdt_culprit` is published to RuntimeStore — queryable via `/status` and MQTT `…/request`.

## MQTT integration

Client ID defaults to `mqtt_client_id` config key (default: `infoclock32`). All topics are prefixed with the client ID.

| Topic | Payload | Action |
|-------|---------|--------|
| `…/push` | text | Scroll once, as soon as the display is free (queued while a timed status is showing) |
| `…/looped` | text | Store and repeat; shown whenever the display is free |
| `…/clear` | — | Clear the looped message |
| `…/brightness` | `0`–`15` | Set display intensity. By day it is saved as `brightness`; during night mode it only lasts until night mode ends |
| `…/power` | `on`\|`off` | Blank / unblank the display (the clock keeps running underneath; not persisted) |
| `…/config` | `key=value` | Set DataStore key (keys containing `password`/`secret` are blocked) |
| `…/reboot` | — | Restart device |
| `…/flash` | `full` (default)\|`neg` | Attention strobe for ~2.4 s (8 blinks): `full` takes over the display strobing the whole matrix lit↔blank; `neg` strobes the current frame against its pixel-inverted negative. Both force the display on for the strobe, then restore the previous frame and the power state. Works at any brightness |
| `…/set_status` | `1`, `1,30`, or `text;minutes;cue` | Start a timed status (preset slot with optional minutes/`eoh`, or free text), see [Timed status](#timed-status-on-air) |
| `…/clear_status` | — | Cancel the timed status |
| `…/request` | key name | Reply to `…/publish/<name>`; looks up DeviceStore (system values like `ip`, `heap`, `uptime`, `ssid`, `rssi`, `mac`, `version`, …), then RuntimeStore (sensor readings, `weather_*`, `wdt_culprit`, `display_brightness`), then DataStore config keys. Keys are case-sensitive; any key containing `assword` is refused |
| `…/status` | — | Device publishes heartbeat JSON (`ip`, `heap`, `uptime`, `ssid`) here every 60 s |

```bash
mosquitto_pub -h <broker> -t infoclock32/push -m "Hello!"
mosquitto_pub -h <broker> -t infoclock32/brightness -m "12"
mosquitto_pub -h <broker> -t infoclock32/config -m "sensor_interval=60"
```

### Home Assistant discovery

With `enable_mqtt_discovery=1` (default), the device publishes retained discovery configs under the standard `homeassistant/` prefix on every (re)connect, and all entities appear automatically under one device card in HA → Settings → Devices & Services → MQTT — zero HA-side configuration. Availability rides a dedicated `…/availability` topic (`online`/retained LWT `offline`), so a crashed device shows as unavailable.

| Entity | Type | Notes |
|--------|------|-------|
| Temperature / Humidity / Pressure | sensors | `temp_c` (strips `°C`), `temp_rh`, `temp_hpa` |
| Free heap / WiFi signal / Uptime | sensors (diagnostic) | DeviceStore values + `uptime_s` (seconds) |
| IP address / WiFi network | sensors (diagnostic) | refreshed by the heartbeat, survives DHCP changes |
| Display | light | slider → `…/brightness` (0–15), on/off → `…/power`; states from `…/publish/display_*` |
| Brightness | number | always-visible 0–15 slider → `…/brightness` (visible even when compact views hide the light's slider) |
| Display power | switch | same `…/power` topic, plain on/off |
| Scroll message | text | text change → `…/push` (max 128 chars) |
| Reboot | button | `…/reboot` |
| Flash display | button | `…/flash` (`full`) — whole-matrix strobe, then the previous frame is restored |
| Flash (negative) | button | `…/flash` (`neg`) — the current frame flickers against its pixel-inverted negative |

Weather is deliberately not mirrored over MQTT — if you want weather in HA, use OpenWeatherMap's own integration directly.

State values are republished (retained) to `…/publish/<key>` on connect and refreshed by the 60 s heartbeat — the same topics `…/request` answers on, so they also work as generic MQTT sensors for other automation systems. To verify: `mosquitto_sub -v -t 'homeassistant/+/infoclock32_#/config'`.

## Logging

All events are written to three destinations simultaneously:

1. **Serial** — 1 Mbaud UART
2. **UDP syslog** — port 514 (set `syslog_server` to enable)
3. **In-memory ring buffer** — last 40 entries, visible at `/log`

Log tags: `SYS`, `DISP`, `TMP`, `WTH`, `LHC`, `MSG`, `NGT`, `SUN`, `LIFE`, `RST` (resto), `SCR`, `MQT`, `HTTP`, `WEB`, `OTA`, `WIFI`, `RES`, `WDT`

## Development

### Project structure

```
infoclock32/
├── include/
│   ├── pins.hpp                  # Board-specific pin definitions
│   ├── sensor.hpp                # Sensor abstract base (temp/humidity/pressure/CO2) + StubSensor
│   ├── sensor_factory.hpp        # createSensorList() — builds sensor list from `sensors` config
│   ├── *_sensor.hpp              # Concrete sensor implementations
│   ├── resource_manager.hpp      # Display arbiter (priority lane, RAII guard, force handover)
│   ├── task_registry.hpp         # Self-registering task list (watchdog + /status)
│   ├── runtime_store.hpp         # Volatile KV store (sensor readings, etc.)
│   ├── device_store.hpp          # Read-only device parameters (ip, heap, uptime, …)
│   ├── data_store.hpp            # Persistent config (LittleFS key=value)
│   ├── mqtt_discovery.hpp        # HA MQTT discovery config builder (pure, host-testable)
│   ├── custom_message.hpp        # Message slots, date windows, countdowns, placeholders
│   ├── life.hpp / sun_times.hpp  # Game of Life step + solar math (pure, host-testable)
│   ├── weather_icons.hpp         # Condition + trend arrow bitmaps
│   ├── pressure_trend.hpp        # Barometric trend classification + slope
│   ├── reboot_utils.hpp          # reboot_with_message() — show "Rebooting" then restart
│   ├── logger.hpp                # logPrintf() / logger_init()
│   ├── graphic_utils.hpp         # scrollMessage(), wipe effects
│   └── http_utils.hpp            # HttpUtils::httpGet()
├── src/
│   ├── main.cpp                  # setup(): init, task creation, boot banner
│   ├── clock_task.cpp            # Clock/date display task (priority lane)
│   ├── hardware_init.cpp         # WiFiManager provisioning + reconnect monitor
│   ├── http_server_task.cpp      # Web server task — routing + /status /log /edit
│   ├── web_ui.cpp                # Shared layout, CSS, HTTP Basic auth
│   ├── actions_handler.cpp       # /actions + /push handlers
│   ├── messages_handler.cpp      # /messages editor
│   ├── wifi_handler.cpp          # /wifi scan + credentials
│   ├── update_handler.cpp        # /update firmware upload
│   ├── mqtt_task.cpp             # MQTT client
│   ├── lhc_status_task.cpp       # LHC Page 1 status + comment (webfd)
│   ├── weather_forecast_task.cpp # OpenWeatherMap forecast
│   ├── sensor_task.cpp           # Sensor polling + RuntimeStore publishing
│   ├── custom_message_task.cpp   # Scheduled messages
│   ├── night_mode_task.cpp       # Auto-dim on schedule
│   ├── sun_times_task.cpp        # Sunrise/sunset widget
│   ├── game_of_life_task.cpp     # Game of Life idle bursts
│   ├── resto_menu_task.cpp       # CERN Novae lunch menus
│   ├── screen_wipe_task.cpp      # Transition effect on display hand-off
│   ├── ota_task.cpp              # ArduinoOTA (gated on ota_password)
│   ├── watchdog_task.cpp         # Watchdog supervisor
│   ├── logger.cpp                # Serial + syslog + ring buffer backend
│   └── graphic_utils.cpp         # Display rendering helpers
├── data/
│   └── config.txt                # Default config (uploaded to LittleFS with uploadfs)
├── tests/host/                   # Host-side checks + desktop prototype
└── platformio.ini                # Build config — 4 target boards
```

### C++ compatibility

The `esp32dev` toolchain (GCC 8.4.0) compiles in **C++14**. Avoid C++17-only aliases:

| Use | Not |
|-----|-----|
| `std::enable_if<…>::type` | `enable_if_t` |
| `std::is_same<…>::value` | `is_same_v` |

The ESP32-C3 custom framework build uses C++17, so these work there but break on `esp32dev`.

### Branches

- `main` — the only branch; all work lands here and releases are cut from `v*` tags

## Troubleshooting

**Device not on the network** — check Serial output at 1 Mbaud; look for the IP address printed at boot. If the AP `infoclock32-setup` appears, WiFi credentials are missing or wrong.

**Web UI not loading** — verify IP, try `http://<hostname>.local/`; check `/log` for HTTP errors.

**Display blank** — check night mode schedule on `/status`; verify brightness > 0 in `/actions`.

**MQTT not connecting** — check `MQT` tag in `/log`; verify broker reachability and credentials in `/edit`.

**OTA not working** — `ota_password` must be non-empty; first flash is always wired.
