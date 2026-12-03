# Review fixes

Fixes for the findings of the code review of 0.7.2 (branch `review-fixes`).
Every item lists what was wrong, what changed, and how it is checked. The
repo's own checks — `tests/host/run.sh`, the prototype scenarios, the
`config_keys` generator and the four firmware builds — must stay green.

## 1. Crashes and reboots

### 1.1 `/log` walked the shared log deque without the mutex

`getLogHistory()` returned `const std::deque<LogEntry>&` and `handle_log()`
iterated it with reverse iterators while `sendContent()` blocked for tens of
milliseconds. Every other task appends to (and, on overflow, `pop_front()`s
from) the same deque inside `logPrintf()` under `logMutex`: a `pop_front()`
frees the chunk the iterator is walking, so rendering `/log` was a
use-after-free.

`getLogHistory()` is gone. `copyLogHistory(vector<LogEntry>&, size_t)` copies
the newest entries under the mutex, and `/log` renders from that snapshot.

### 1.2 Syslog did a blocking DNS lookup per log line, on one shared socket

`sendSyslog()` called `udp.beginPacket(syslogServer.c_str(), 514)`, i.e.
`gethostbyname()`, on every line. With `syslog_server` set to a hostname and the
DNS server away, that blocks for seconds — including in the watchdog supervisor,
the only TWDT subscriber, which then misses its 5 s feed and panics. All tasks
also used the one `WiFiUDP` object without a lock, so datagrams interleaved.

The destination is now worked out once: a literal IP needs no lookup at all,
a hostname is resolved once and retried at most once a minute, and the send path
is serialized by its own mutex with a bounded 50 ms wait.

### 1.3 Watchdog grace was smaller than a legal HTTP fetch

`HttpUtils::doGet()` can block for a request-line wait (45 s) plus connect (8 s),
TLS handshake (15 s) and body (10 s idle). `resto_menu_task` announced
`(restaurants + 1) * 15 s` of grace for the whole loop and `weather_forecast_task`
issued two requests between beats with a 120 s timeout, so a slow API looked like
a hung task: warn, then `esp_restart()`, then the same thing after the next boot.

The bounds now live in `http_utils.hpp` (`kRequestWorstCaseMs` and the parts it is
summed from), `doGet()` announces `kRequestWorstCaseMs` itself before it blocks,
and the resto loop beats between restaurants instead of guessing a total.

### 1.4 A timed status disabled watchdog supervision for every task

`status_task` called `task_grace_all(elapsedMs + 90000)` every 250 ms for the
whole status, which can last 12 h: a genuinely wedged MQTT, web or sensor task
could never be classified stale during (and for ~90 s after) any timed status.

`renewHold()` now extends the grace of exactly the tasks the hold is blocking —
the pending display requests — via `ResourceManager::extendWaiterGrace()`
(TaskRegistry::extendForHandle). `task_grace_all()`/`extendAll()` are removed;
game of life used them for the same reason and needed no change at the call site.

### 1.5 A config save could delete the only config

`DataStore::save_to_file()` ignored the result of its `wf.printf()` calls, so a
full filesystem truncated `/config.txt` silently, and when the rename failed it
removed the live file *before* retrying — a second failure left nothing. The
permission bits and every line written mattered: Wi-Fi and MQTT credentials live
in that file.

The whole file is built in memory first, written with one checked
`File::write()`, and a short write removes the temp file instead of renaming it.
`write_file_atomic()` moves the current file to `.bak` (never deletes it) if
renaming over it is refused, and restores it when the retry fails too. Every
failure is logged through `logPrintf`, so it shows on `/log`, and the function
returns `bool`.

### 1.6 `/edit` and the other saves fought over one temp file

`handle_file_edit()` wrote `/config.txt.tmp` and renamed it, bypassing the
`save_mutex_` that `save_to_file()` uses precisely to serialize that temp file.
A save from `/wifi`, `/actions`, the MQTT task or night mode could interleave and
win the rename, after which `/edit` reloaded settings the user never saved while
reporting success.

The whole-file replace is now `DataStore::replace_config(filename, text,
reload_failed)`, which takes the same lock, and `/edit` reports the real reload
result instead of always printing "Saved and reloaded".

### 1.7 Serial console could starve the housekeeping task

`serial_console_poll()` looped `while (Serial.available() > 0)` and saved the
config to flash per `set` line, so a continuous stream kept it inside one tick:
no heartbeat, watchdog warn at 90 s, reboot — repeatable, and the culprit was
even stored in RTC memory.

The poll is now bounded per tick by `SerialPollBudget` (serial_cmd.hpp): at most
256 bytes consumed and at most 2 lines executed, so however much arrives, the
tick returns and the flash writes per tick are capped. Remaining bytes are read
on the next tick. Host-checked in `tests/host/serial_cmd_check.cpp` — note that
`serial_console_task.cpp` is not part of the prototype build, which is why this
finding survived the first round of fixes.

## 2. Silent data loss

### 2.1 MQTT `/config` never reached the flash

`onMessage()` called `DataStore::set_value()` only, logged success, and the README
promises the setting is saved. Every other write path saves; a value set over
MQTT was gone after the next reboot or OTA.

The handler now saves `/config.txt` and says so when the save fails.

### 2.2 Values that could not survive the file were accepted

`set_value()` took any length, but `parseConfigText()` drops a line longer than
127 characters: a long `message_<n>_text` was stored, shown as saved, ignored at
the next boot and then removed from the file by the following save.

`configLineFits()` (config_parse.hpp) rejects such a key/value pair at
`set_value()` time, with a log line; `set_value()` returns `bool` so callers can
report it (used by `/actions` for the web password).

### 2.3 NaN/inf and out-of-range calibration offsets

`sscanf("%f")` accepts `nan` and `inf`, and nothing validated the offsets:
`temp_offset=nan` published a NaN temperature, and `co2_offset=inf` reached
`(int)(reading + offset)`, a float→int conversion of inf/NaN (undefined
behaviour). `parse_value(float)` now treats a non-finite result as unparsable,
and `clampOffsets()` bounds the four offsets to ±20 °C, ±20 %RH, ±50 hPa and
±1000 ppm.

### 2.4 `sensor_hold_s=0` showed each reading for 0 ms

The default passed `holdMs = 0` to the scroller, whose hold loop runs zero times,
so the four `auto` readings were drawn back-to-back in a few milliseconds and only
the last was readable — the opposite of what the README promises ("quick ~2 s
flash"). `0` now maps to the `-1` "no explicit hold" path.

## 3. Security

### 3.1 HTTPS was unverified by default

`tls_verify` defaulted to 0 and every caller passed `insecure=true`, so no
certificate was checked while the OpenWeatherMap key travelled in the URL and
the Novae group code in a header: anyone on the path could read the keys and feed
the clock forged weather. Verification is now the default (`tls_verify` defaults
to `1`, `insecure=false` forces it), the opt-out is reported by
`securityWarnings()` at boot, and a build without the CA bundle says so instead
of silently falling back.

### 3.2 No size or time bound on a response

The body reader only had a 10 s *idle* timeout, reset by every byte, and the
buffered path called `getString()` on whatever arrived. A trickling or hostile
server could hold the single global request line — and the task — indefinitely,
feeding 1.3.

`BodyStream` now has a wall-clock budget (`kBodyBudgetMs`) and a size cap
(`kMaxBodyBytes`), the buffered path refuses an oversized `Content-Length`
before allocating, and the stop reason is logged.

### 3.3 Basic-auth decode buffer capped the password

`unsigned char decoded[64]` made `mbedtls_base64_decode()` fail with
`BUFFER_TOO_SMALL` for a password of roughly 47+ characters, so every request
with the *correct* password got 401 — a permanent lock-out until the config was
edited over USB. The buffer is now sized from the header, and `/actions` refuses
a password longer than `kMaxWebPassword` (32) with a visible message.

### 3.4 Login throttle ran on 32-bit `millis()` seconds

`nowSeconds()` was `millis() / 1000`, which wraps after 49.7 days while
`AuthThrottle` stores absolute times: a lock-out active across the wrap reported
`retryAfter()` of ~4.29 million seconds, i.e. weeks instead of a minute. It now
uses 64-bit `esp_timer_get_time()` seconds.

### 3.5 `/api/status` broke on an SSID with a quote

`WiFi.SSID()`, the hostname and the display holder name went into `snprintf`
unescaped. An SSID is chosen by whoever runs the access point (32 arbitrary
bytes); a quote in it produced invalid JSON, and since the home and status pages
poll this endpoint every 2 s and call `r.json()`, the live view then froze
silently. All three are escaped through `ha_discovery::json_escape()`, and the
buffer has room for the escapes.

### 3.6 `/` and `/status` were readable without credentials

With `web_password` set, both pages stayed open and exposed SSID, IP, hostname,
MQTT broker, firmware/chip and the task/stack table, while `/api/status` and
`/api/history` required auth. They now use `is_authenticated()` like the rest;
`/push` and `/metrics` stay open as documented.

### 3.7 `mqtt_client_id` was used verbatim as a subscription filter

`mqttClient.subscribe(clientId + "/+")` with a config-supplied id containing
`+` or `#` widened the filter (id `+` subscribes to `+/+`), so the device reacted
to other devices' command topics; `/` moved it into another topic branch.
`sanitizeMqttClientId()` keeps `A-Z a-z 0-9 - _` (max 32) and falls back to the
default when nothing usable is left.

## 4. Display and scheduling

### 4.1 A preempted holder kept drawing and renewing

`renewHold()` stamped progress unconditionally and `DisplayHold::keepGoing()`
never checked who was calling, so after a forced handover the old holder kept
writing into the shared frame buffer (unsynchronised with the new holder) and kept
the new holder's handover timer fresh — the manager could never rescue the
display from a task that then wedged. `renewHold()` is now a no-op unless the
caller is the granted task, and `keepGoing()` stops the loop when the display was
taken away.

### 4.2 Out-of-bounds canvas read in `scrollCanvas()` with `step > 1`

`last = canvas.width() - display.width() + steps` let `copyCanvasToDisplay()`
read up to `steps - 1` bytes past the `GFXcanvas1` heap buffer. All current
callers use `step = 1`, so this was latent. The extra term is gone and
`scroll_duration_ms()` (which models the same loop) was updated to match.

### 4.3 Long custom messages were never shown in full

`scrollMessage(display, d, 25)` used the shared `display_min_hold_s` slice, and
the always-waiting clock cut the scroll at roughly 66 characters: a longer
`message_<n>_text` restarted from the beginning and its tail never appeared.
The message scroller now sizes its slice with `scroll_slice_ms()` +
`scroll_duration_ms()`, as the resto and LHC tasks already did.

### 4.4 Housekeeping refreshed the MAX7219 while a holder was drawing

`if (!rm.getCurrentHolder()) rm.getResourceRef().refreshIdle()` is a
check-then-act: a holder can be granted in between, and its frame then interleaves
with the control-register writes. `LMDS::display()` and `LMDS::refreshIdle()` now
share a mutex around the SPI transactions, so the two can no longer interleave.

## 5. Diagnostics that lied

- `esp_task_wdt_add(nullptr)` result ignored (watchdog_task): a failed
  subscription left the supervisor unguarded without a word. It is reported now.
- `xTaskCreate()` results ignored for every task except `SensorTask` (main.cpp):
  on heap exhaustion a feature silently never ran — including the web server.
  `start_task()` logs the failure.
- The task table on `/status` read `TaskRegistry` rows outside the critical
  section while `Push`/`Status` re-register themselves. `entryInfo()` copies
  name and stack size under the lock.
- The resto list printed the same menu for unknown restaurant numbers
  (`codeToId()` fell back to restaurant 1) and did not deduplicate or cap
  `resto_restaurants`, so `3,3,3,…` serialized dozens of TLS fetches.
  `resto_ids.hpp` holds the table and the parse: unknown numbers are dropped,
  duplicates collapse, at most three entries survive.
- An I2C address was cast to `uint8_t` without validation (`bme280_addr=300`
  became `0x2C`). `i2cAddr()` accepts only `0x08..0x77` and logs the fallback.
- HTTP redirects were treated as failures (no `setFollowRedirects()`), so an
  endpoint moving to https would silently kill a widget. Redirects are followed.

## Not changed

**Body caps are enforced after `WebServer` has already allocated the body.**
`WebServer::_parseRequest()` mallocs `Content-Length` bytes and copies them into a
`String` before a handler runs, so `kMaxConfigBody` / `kMaxMessagesBody` cannot
prevent the allocation. A failed allocation drops the request (the framework
handles that), but a pathological query string can still exhaust the heap from an
unauthenticated client. Closing this needs the request pre-parser — either a
different HTTP server (`esp_http_server` with bounded body handlers) or a socket
layer in front of `WebServer` — which is out of scope for a fix branch. The
device is a plain-HTTP LAN device by design (see the security notes in the
README); `/push` and `/metrics` are the only unauthenticated routes and they carry
no body.

## Verification

| Check | Command | Result |
|---|---|---|
| Host unit checks (incl. new `parse_utils_check`, `resto_ids_check`) | `./tests/host/run.sh` | pass |
| Resource manager stress (host) | part of `run.sh` | pass |
| Prototype scenarios (real tasks, virtual sensors) | `./tests/host/prototype/scenarios.sh --slow` | pass |
| Config key documentation | `python3 tools/gen_config_keys.py --check` | pass |
| Firmware, all four boards | `pio run -e esp32dev -e esp32-c3-devkitm-1 -e esp32-s2-saola-1 -e esp32-s3-devkitc-1` | pass |
| GitHub Actions CI | CI workflow on the branch | pass |
