#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_wifi.h>
#include <cstring>
#include <atomic>
#include <wifi_cache.h>
#include <wifi_policy.hpp>
#include <wifi_events.hpp>
#include <freertos/queue.h>
#include <ESPmDNS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string>
#include <data_store.hpp>
#include <logger.hpp>
#include <task_registry.hpp>
#include <resource_manager.hpp>
#include <LMDS.hpp>
#include <graphic_utils.hpp>
#include <display_strings.hpp>

static volatile bool s_ap_mode = false;   // true while not connected to any AP
static volatile bool s_unprovisioned = false;   // no credentials anywhere at boot
static std::string s_hostname = "infoclock32";

bool wifi_is_ap_mode() { return s_ap_mode; }

static void start_mdns()
{
    if (MDNS.begin(s_hostname.c_str()))
        logPrintf("WIFI", "mDNS started — http://%s.local", s_hostname.c_str());
    MDNS.addService("http", "tcp", 80);
}

void wifi_erase_cache()
{
    WiFi.mode(WIFI_STA);                          // driver must be started
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);     // the erase has to hit flash
    wifi_config_t empty;
    memset(&empty, 0, sizeof(empty));
    esp_wifi_set_config(WIFI_IF_STA, &empty);
    WiFi.disconnect(false, true);
}

// Some ESP32-C3 boards (small clones with a weak antenna match) cannot complete
// an association at full TX power: the AP is visible but phones get "connection
// failed". `wifi_tx_dbm` (e.g. 8.5) caps the power; unset leaves the default.
// The radio must already be started, so call this after WiFi.mode().
static void apply_tx_power()
{
    float dbm = DataStore::getInstance().get_value<float>("wifi_tx_dbm", 0.0f);
    if (dbm <= 0.0f) return;
    int quarters = (int)(dbm * 4.0f + 0.5f);          // esp_wifi unit: 0.25 dBm
    quarters = max(8, min(84, quarters));
    WiFi.setTxPower((wifi_power_t)quarters);
    logPrintf("WIFI", "TX power capped at %.2f dBm", quarters / 4.0f);
}

// ── Access point choice (issue #11) ───────────────────────────────────────────
// The core defaults to WIFI_FAST_SCAN: join the FIRST access point found with
// the SSID. On a mesh (one SSID, several APs) that can be a distant extender
// while the main router is next to the clock. Scan every channel and take the
// strongest instead. The scan method is copied into the driver config by each
// WiFi.begin(ssid, pass); WiFi.begin() without arguments (WiFiManager, the
// core's auto-reconnect) and WiFi.reconnect() reuse the driver's current
// config, so patch that too. Call after WiFi.mode().
static void prefer_strongest_ap()
{
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

    wifi_config_t conf;
    if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK)
        return;
    if (conf.sta.scan_method == WIFI_ALL_CHANNEL_SCAN &&
        conf.sta.sort_method == WIFI_CONNECT_AP_BY_SIGNAL)
        return;
    conf.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    conf.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    // Storage mode left as it is: this writes back the driver's own pair, so
    // even with flash storage the NVS cache keeps the same credentials (#3).
    esp_wifi_set_config(WIFI_IF_STA, &conf);
}

// ── Connect / disconnect log (issue #11) ──────────────────────────────────────
// The driver's events arrive on the core's event task (small stack, and
// logPrintf also sends syslog over the network that just went away), so the
// handler only queues plain data; the housekeeping tick logs it.
static QueueHandle_t       s_evtQueue = nullptr;
static std::atomic<unsigned> s_evtDropped{0};
static wifi_events::Deduper s_evtDedup;
static uint32_t            s_evtSummaryMs = 0;

static void on_wifi_event(arduino_event_id_t id, arduino_event_info_t info)
{
    wifi_events::Event e{};
    if (id == ARDUINO_EVENT_WIFI_STA_CONNECTED)
    {
        e.kind    = wifi_events::Kind::Connected;
        e.channel = info.wifi_sta_connected.channel;
        memcpy(e.bssid, info.wifi_sta_connected.bssid, 6);
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
            e.rssi = ap.rssi;
    }
    else if (id == ARDUINO_EVENT_WIFI_STA_DISCONNECTED)
    {
        e.kind   = wifi_events::Kind::Disconnected;
        e.reason = info.wifi_sta_disconnected.reason;
        e.rssi   = info.wifi_sta_disconnected.rssi;
        memcpy(e.bssid, info.wifi_sta_disconnected.bssid, 6);
    }
    else
    {
        return;
    }
    if (!s_evtQueue || xQueueSend(s_evtQueue, &e, 0) != pdTRUE)
        s_evtDropped++;
}

static void wifi_events_start()
{
    if (s_evtQueue)
        return;
    s_evtQueue = xQueueCreate(16, sizeof(wifi_events::Event));
    WiFi.onEvent(on_wifi_event, ARDUINO_EVENT_WIFI_STA_CONNECTED);
    WiFi.onEvent(on_wifi_event, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}

static void log_repeats(unsigned n)
{
    if (n)
        logPrintf("WIFI", "  (previous failure repeated %u more time%s)", n, n == 1 ? "" : "s");
}

// Logs what the event handler queued. Runs on the housekeeping tick.
static void wifi_events_drain()
{
    if (!s_evtQueue)
        return;
    wifi_events::Event e;
    char bssid[18];
    while (xQueueReceive(s_evtQueue, &e, 0) == pdTRUE)
    {
        const wifi_events::Decision d = s_evtDedup.accept(e);
        if (d.action == wifi_events::Action::Suppress)
            continue;
        log_repeats(d.repeatsBefore);
        wifi_events::formatBssid(e.bssid, bssid, sizeof(bssid));
        const char* why = WiFi.disconnectReasonName((wifi_err_reason_t)e.reason);
        switch (d.action)
        {
        case wifi_events::Action::LogConnected:
            logPrintf("WIFI", "joined AP %s, channel %u, RSSI %d dBm",
                      bssid, (unsigned)e.channel, (int)e.rssi);
            break;
        case wifi_events::Action::LogLinkLost:
            logPrintf("WIFI", "disconnected from AP %s: reason %u (%s), RSSI %d dBm",
                      bssid, (unsigned)e.reason, why, (int)e.rssi);
            break;
        default:
            logPrintf("WIFI", "connect attempt failed (AP %s): reason %u (%s)",
                      bssid, (unsigned)e.reason, why);
            break;
        }
        s_evtSummaryMs = millis();
    }
    // A long outage: say every 10 min that it is still failing the same way.
    if (millis() - s_evtSummaryMs >= 600000)
    {
        log_repeats(s_evtDedup.takeRepeats());
        s_evtSummaryMs = millis();
    }
    if (unsigned lost = s_evtDropped.exchange(0))
        logPrintf("WIFI", "%u Wi-Fi event(s) not logged (queue full)", lost);
}

// Keeps the "join <hostname>-setup, open 192.168.4.1" instructions on the
// matrix for as long as the device is in setup mode (issue #9): while the
// boot portal blocks setup() and while the fallback AP is up. Unprovisioned
// devices repeat it back to back; a device whose saved network is merely
// unreachable shows it every 30 s so the clock stays readable in between.
//
// The task only exists while the device is offline: enter_ap_mode() starts
// it and it deletes itself once connected, returning its 4 KB stack to the
// heap for the normal (online) case.
static std::atomic<bool> s_hint_running{false};

static void setup_hint_task(void* /*pv*/)
{
    registerTask("SetupHint", 4096, 120000);
    for (;;)
    {
        task_heartbeat();
        if (!s_ap_mode)
        {
            // Drop the flag before the final check: an enter_ap_mode() racing
            // with this exit either sees the flag down and starts a new task,
            // or this task sees s_ap_mode back up and keeps going. Taking the
            // flag back is a CAS, so if enter_ap_mode() already started a
            // replacement this task still exits (never two hint tasks).
            s_hint_running = false;
            bool expected = false;
            if (!s_ap_mode || !s_hint_running.compare_exchange_strong(expected, true))
            {
                task_mark_exited();
                vTaskDelete(nullptr);
            }
        }
        if (s_ap_mode)
        {
            const DisplayStrings& tr = display_strings(
                parse_lang(DataStore::getInstance().get_value("language", "en")));
            std::string msg = std::string(tr.ap_connect) + s_hostname + "-setup  " +
                              tr.ap_browse + " 192.168.4.1";
            task_heartbeat_grace(120000);   // FIFO wait + scroll
            if (auto display = ResourceManager<LMDS>::getInstance().acquire())
                scrollMessage(msg, display, 40);
            task_heartbeat();
            vTaskDelay((s_unprovisioned ? 1000 : 30000) / portTICK_PERIOD_MS);
        }
        else
        {
            vTaskDelay(1000 / portTICK_PERIOD_MS);
        }
    }
}

// Mark the device offline and make sure the setup hint is scrolling. Cheap to
// call repeatedly (the monitor does, every pass while offline).
static void enter_ap_mode()
{
    s_ap_mode = true;
    bool expected = false;
    if (s_hint_running.compare_exchange_strong(expected, true) &&
        xTaskCreate(setup_hint_task, "SetupHint", 4096, nullptr, 1, nullptr) != pdPASS)
    {
        s_hint_running = false;
        logPrintf("WIFI", "setup hint task could not start (heap %u)",
                  (unsigned)esp_get_free_heap_size());
    }
}

// Short-lived task for the "SSID  IP  hostname.local" scroll after a
// reconnect: the scroll can wait in the display FIFO for a minute, which the
// housekeeping tick must not.
static void net_info_task(void* pv)
{
    registerTask("NetInfo", 4096, 120000);
    std::string* msg = static_cast<std::string*>(pv);
    task_heartbeat_grace(120000);   // FIFO wait + scroll
    if (auto display = ResourceManager<LMDS>::getInstance().acquire())
        scrollMessage(*msg, display, 30);
    delete msg;
    task_mark_exited();
    vTaskDelete(nullptr);
}

// Persistent Wi-Fi watchdog, ticked every 5 s by the housekeeping task once
// hardware_init() has finished. Survives the WiFiManager portal closing:
// whenever the STA link drops (or boot ended offline) it retries every 30 s -
// with the config.txt credentials when they exist (the driver's own copy may
// have been erased), otherwise with whatever the driver holds (see
// wifi_policy.hpp).
//
// Fallback AP: the WiFiManager portal only lives for its boot-time timeout,
// so while offline we raise a plain soft-AP (web UI at 192.168.4.1, /wifi
// page edits the credentials) after wifi_ap_after_s and drop it on reconnect.
static std::atomic<bool> s_monStarted{false};   // set last by wifi_monitor_start()
static struct
{
    bool        wasConnected = false;
    int         apAfterS = 60;
    std::string apName;
    bool        apUp = false;
    uint32_t    offlineSinceMs = 0;
    int         ticksToRetry = 0;
} s_mon;

static void wifi_monitor_start()
{
    // Connected at boot: main.cpp already scrolls the network info after the banner.
    s_mon.wasConnected   = WiFi.status() == WL_CONNECTED;
    s_mon.apAfterS       = max(0, DataStore::getInstance().get_value<int>("wifi_ap_after_s", 60));
    s_mon.apName         = s_hostname + "-setup";
    s_mon.offlineSinceMs = millis();
    s_monStarted         = true;
}

void wifi_monitor_tick()
{
    wifi_events_drain();   // also while the boot portal blocks hardware_init()

    if (!s_monStarted)
        return;   // hardware_init() still running (setup portal)

    if (WiFi.status() == WL_CONNECTED)
    {
        if (s_mon.apUp)
        {
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_STA);
            s_mon.apUp = false;
            logPrintf("WIFI", "fallback AP closed");
        }
        if (!s_mon.wasConnected)
        {
            s_mon.wasConnected = true;
            s_ap_mode = false;
            s_unprovisioned = false;
            logPrintf("WIFI", "connected, IP=%s",
                      WiFi.localIP().toString().c_str());
            start_mdns();
            if (DataStore::getInstance().get_value<int>("show_ip_on_boot", 1))
            {
                auto* msg = new std::string(std::string(WiFi.SSID().c_str()) + "  " +
                                            WiFi.localIP().toString().c_str() + "  " +
                                            s_hostname + ".local");
                if (xTaskCreate(net_info_task, "NetInfo", 4096, msg, 1, nullptr) != pdPASS)
                    delete msg;
            }
        }
        return;
    }

    if (s_mon.wasConnected)
    {
        logPrintf("WIFI", "link lost — retrying every 30 s");
        s_mon.offlineSinceMs = millis();
    }
    s_mon.wasConnected = false;
    enter_ap_mode();

    if (!s_mon.apUp && s_mon.apAfterS > 0 &&
        millis() - s_mon.offlineSinceMs >= (uint32_t)s_mon.apAfterS * 1000)
    {
        WiFi.mode(WIFI_AP_STA);
        s_mon.apUp = WiFi.softAP(s_mon.apName.c_str());
        apply_tx_power();
        logPrintf("WIFI", "offline for %d s — fallback AP %s at %s",
                  s_mon.apAfterS, s_mon.apName.c_str(), WiFi.softAPIP().toString().c_str());
    }

    if (s_mon.ticksToRetry-- <= 0)
    {
        // Re-read each time: /wifi or the portal may have changed them.
        auto& ds = DataStore::getInstance();
        const std::string ssid = ds.get_value("wifi_ssid", "");
        if (wifi_policy::retryMethod(!ssid.empty()) == wifi_policy::Retry::BeginWithConfig)
        {
            WiFi.persistent(false);   // never let a retry rewrite the NVS cache
            WiFi.begin(ssid.c_str(), ds.get_value("wifi_password", "").c_str());
        }
        else
        {
            WiFi.reconnect();   // no-op if the device never had credentials
        }
        s_mon.ticksToRetry = 5;   // 6 ticks x 5 s = every 30 s
    }
}

void hardware_init()
{
    Serial.println("hardware_init: start");

    auto& ds = DataStore::getInstance();
    s_hostname = ds.get_value("hostname", "infoclock32");
    std::string ssid     = ds.get_value("wifi_ssid", "");
    std::string password = ds.get_value("wifi_password", "");

    int portal_timeout_s = max(30, min(600,
        ds.get_value<int>("wifi_portal_timeout_s", 180)));

    WiFi.setHostname(s_hostname.c_str());

    std::string apName = s_hostname + "-setup";

    // config.txt is the single source of truth for station credentials.
    // The setup portal is just another editor of the file: whatever is
    // provisioned there is mirrored into wifi_ssid/wifi_password, so the
    // /wifi page, /edit and the portal all write the same keys and a
    // provisioned device boots straight from the file.
    static WiFiManager wm;
    wm.setHostname(s_hostname.c_str());
    wm.setConfigPortalTimeout(portal_timeout_s);
    wm.setBreakAfterConfig(true);
    wm.setSaveConfigCallback([&wm]() {
        auto& ds = DataStore::getInstance();
        ds.set_value("wifi_ssid",     std::string(wm.getWiFiSSID().c_str()));
        ds.set_value("wifi_password", std::string(wm.getWiFiPass().c_str()));
        ds.save_to_file("/config.txt");
        logPrintf("WIFI", "portal credentials saved to config, SSID=%s",
                  wm.getWiFiSSID().c_str());
    });

    // The portal blocks this function; the hint task keeps the instructions
    // scrolling meanwhile (the display is initialised before hardware_init).
    wm.setAPCallback([](WiFiManager*) { enter_ap_mode(); });

    bool connected = false;
    wifi_events_start();
    WiFi.mode(WIFI_STA);
    // Mains-powered: modem sleep only adds latency and packet loss, which
    // stalled web updates (issue #4). Set before the first connect, not after
    // it: the core keeps the setting and re-applies it whenever the station
    // starts, so it also covers a link that only comes up later (router still
    // booting after a power cut, fallback AP, setup portal).
    WiFi.setSleep(false);
    apply_tx_power();
    prefer_strongest_ap();

    // Nothing to connect to (fresh flash or /forget_wifi): the portal is the
    // only way forward, so keep it open until someone provisions the device
    // instead of timing out into a gap with no setup network (issue #9).
    if (ssid.empty() && !wm.getWiFiIsSaved())
    {
        s_unprovisioned = true;
        wm.setConfigPortalTimeout(0);
        logPrintf("WIFI", "no credentials — setup portal stays open until provisioned");
    }
    if (!ssid.empty())
    {
        // Try the config.txt credentials first — without persisting them, so
        // the attempt cannot rewrite the NVS cache (issue #3).
        WiFi.persistent(false);
        logPrintf("WIFI", "trying config.txt credentials, SSID=%s", ssid.c_str());
        WiFi.begin(ssid.c_str(), password.c_str());
        for (int i = 0; i < 100; i++)
        {
            wl_status_t st = WiFi.status();
            if (st == WL_CONNECTED ||
                st == WL_NO_SSID_AVAIL ||     // SSID not in the air
                st == WL_CONNECT_FAILED)      // rejected by the AP
                break;
            vTaskDelay(100 / portTICK_PERIOD_MS);
        }
        connected = WiFi.status() == WL_CONNECTED;
        if (connected)
            logPrintf("WIFI", "connected with config.txt credentials");
        else
            logPrintf("WIFI", "config.txt credentials failed (status %d)", (int)WiFi.status());
    }

    if (!connected)
    {
        const wifi_policy::BootFailurePlan plan =
            wifi_policy::onBootFailure(!ssid.empty(), (int)WiFi.status());
        if (plan.eraseDriverCache)
        {
            // The AP rejected the file's credentials: erase the stored pair
            // so a stale cache cannot outvote it, and autoConnect() opens the
            // portal directly (no doomed stored-credentials attempt first).
            wifi_erase_cache();
            logPrintf("WIFI", "credentials rejected - opening setup portal at %s / 192.168.4.1",
                      apName.c_str());
        }
        if (plan.openPortal)
        {
            // With wifi_ssid blank this still tries the NVS pair first — the
            // recovery hatch for a freshly reflashed filesystem.
            connected = wm.autoConnect(apName.c_str());
        }
        else
        {
            // Network not visible / slow (router still booting after a power
            // cut, out of range): keep the credentials and go on offline; the
            // monitor retries with them and opens the fallback AP if needed.
            logPrintf("WIFI", "network not reachable yet - continuing offline, retrying every 30 s");
        }
    }

    if (connected)
    {
        s_ap_mode = false;
        s_unprovisioned = false;
        logPrintf("WIFI", "connected, IP=%s",
                  WiFi.localIP().toString().c_str());
        start_mdns();
    }
    else
    {
        enter_ap_mode();
        logPrintf("WIFI", "offline - retrying every 30 s; fallback AP %s after wifi_ap_after_s",
                  apName.c_str());
    }

    wifi_monitor_start();
}
