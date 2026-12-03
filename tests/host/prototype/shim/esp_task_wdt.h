#pragma once
// Host shim: the hardware task watchdog does not exist on the host. The
// software supervisor (watchdog_task) does all the work, exactly like on
// device where it feeds the TWDT.
#include <stdint.h>

// Device parity for the error type of the esp_task_wdt_* calls (esp_err.h).
typedef int esp_err_t;
#define ESP_OK 0

inline esp_err_t esp_task_wdt_add(void*) { return ESP_OK; }
inline esp_err_t esp_task_wdt_reset() { return ESP_OK; }
