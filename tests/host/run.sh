#!/bin/sh
# Host-side tests for the pure headers in include/ (no hardware needed).
# Run from anywhere: ./tests/host/run.sh
set -e
cd "$(dirname "$0")"
CXXFLAGS="-std=c++17 -Wall -Wextra -Istubs -I../../include"

c++ $CXXFLAGS custom_message_check.cpp -o custom_message_check
c++ $CXXFLAGS sun_times_check.cpp     -o sun_times_check
c++ $CXXFLAGS life_step_check.cpp     -o life_step_check
c++ $CXXFLAGS weather_icons_check.cpp -o weather_icons_check
c++ $CXXFLAGS weather_wmo_check.cpp   -o weather_wmo_check
c++ $CXXFLAGS weather_wind_check.cpp  -o weather_wind_check
c++ $CXXFLAGS sensor_history_check.cpp -o sensor_history_check
c++ $CXXFLAGS pressure_trend_check.cpp -o pressure_trend_check
c++ $CXXFLAGS sensor_display_check.cpp    -o sensor_display_check
c++ $CXXFLAGS sensor_factory_check.cpp  -o sensor_factory_check
c++ $CXXFLAGS sensor_merge_check.cpp    -o sensor_merge_check
c++ $CXXFLAGS sim_sensor_check.cpp      -o sim_sensor_check
c++ $CXXFLAGS secret_keys_check.cpp     -o secret_keys_check
c++ $CXXFLAGS config_utils_check.cpp    -o config_utils_check
c++ $CXXFLAGS security_utils_check.cpp -o security_utils_check
c++ $CXXFLAGS html_utils_check.cpp      -o html_utils_check
c++ $CXXFLAGS config_parse_check.cpp    -o config_parse_check
c++ $CXXFLAGS parse_utils_check.cpp     -o parse_utils_check
c++ $CXXFLAGS resto_ids_check.cpp       -o resto_ids_check
c++ $CXXFLAGS message_utils_check.cpp   -o message_utils_check
c++ $CXXFLAGS ca_bundle_check.cpp      -o ca_bundle_check
c++ $CXXFLAGS ota_image_check.cpp      -o ota_image_check
c++ $CXXFLAGS veml_range_check.cpp     -o veml_range_check
c++ $CXXFLAGS wifi_policy_check.cpp    -o wifi_policy_check
c++ $CXXFLAGS wifi_events_check.cpp    -o wifi_events_check
c++ $CXXFLAGS log_policy_check.cpp     -o log_policy_check
c++ $CXXFLAGS mqtt_config_check.cpp    -o mqtt_config_check
c++ $CXXFLAGS menu_filter_check.cpp    -o menu_filter_check
c++ $CXXFLAGS tick_utils_check.cpp     -o tick_utils_check
c++ $CXXFLAGS linear_cal_check.cpp     -o linear_cal_check
c++ $CXXFLAGS lhc_text_check.cpp       -o lhc_text_check
c++ $CXXFLAGS clock_face_check.cpp      -o clock_face_check
c++ $CXXFLAGS wdt_check.cpp            -o wdt_check
c++ $CXXFLAGS uptime_check.cpp         -o uptime_check
c++ $CXXFLAGS mqtt_discovery_check.cpp -o mqtt_discovery_check
c++ $CXXFLAGS auto_brightness_check.cpp -o auto_brightness_check
c++ $CXXFLAGS i2c_detect_check.cpp      -o i2c_detect_check
c++ $CXXFLAGS i2c_scan_check.cpp        -o i2c_scan_check
c++ $CXXFLAGS display_strings_check.cpp -o display_strings_check
c++ $CXXFLAGS serial_cmd_check.cpp      -o serial_cmd_check
c++ $CXXFLAGS time_valid_check.cpp      -o time_valid_check
c++ $CXXFLAGS scroll_timing_check.cpp   -o scroll_timing_check
c++ $CXXFLAGS status_state_check.cpp    -o status_state_check
c++ $CXXFLAGS config_backup_check.cpp   -o config_backup_check
c++ $CXXFLAGS weather_locations_check.cpp -o weather_locations_check
c++ $CXXFLAGS deprecated_keys_check.cpp -o deprecated_keys_check

# Guard: the tracked data/config.txt is written back by the device, so make
# sure no secret ever gets committed in it.
for key in wifi_password ota_password web_password ow_api_key weather_api_key mqtt_password; do
    val=$(grep -E "^${key}=" ../../data/config.txt | head -n1 | cut -d= -f2-)
    if [ -n "$val" ]; then
        echo "FAIL: data/config.txt has a non-empty $key - do not commit secrets"
        exit 1
    fi
done
echo "config secrets guard passed"

./custom_message_check
./sun_times_check
./display_strings_check
./life_step_check
./weather_icons_check
./weather_wmo_check
./weather_wind_check
./sensor_history_check
./pressure_trend_check
./sensor_display_check
./sensor_factory_check
./sensor_merge_check
./sim_sensor_check
./secret_keys_check
./config_utils_check
./security_utils_check
./html_utils_check
./config_parse_check
./parse_utils_check
./resto_ids_check
./message_utils_check
./ca_bundle_check
./ota_image_check
./veml_range_check
./wifi_policy_check
./wifi_events_check
./log_policy_check
./mqtt_config_check
./menu_filter_check
./tick_utils_check
./linear_cal_check
./lhc_text_check
./clock_face_check
./wdt_check
./uptime_check
./mqtt_discovery_check
./auto_brightness_check
./i2c_detect_check
./i2c_scan_check
./serial_cmd_check
./time_valid_check
./scroll_timing_check
./status_state_check
./config_backup_check
./weather_locations_check
./deprecated_keys_check

# ── ResourceManager handshake stress (host prototype shim) ───────────────────
echo "── resource manager stress ──"
if ( cd prototype && ./build.sh rm_stress > /dev/null 2>&1 && ./rm_stress > rm_stress.log 2>&1 ); then
    grep -E "\[rm_stress\]|all resource manager stress|forcing handover" prototype/rm_stress.log
else
    echo "resource manager stress FAILED — last log lines:"
    tail -30 prototype/rm_stress.log 2>/dev/null
    exit 1
fi
rm -f prototype/rm_stress.log
