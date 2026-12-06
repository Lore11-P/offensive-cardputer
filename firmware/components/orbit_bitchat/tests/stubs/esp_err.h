#pragma once
// Host stub: enough of the ESP error surface for BitchatProtocol.cpp to compile
// outside ESP-IDF. Only the symbols that file actually touches are declared.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int esp_err_t;

#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NVS_BASE 0x1100
#define ESP_ERR_NVS_NOT_FOUND (ESP_ERR_NVS_BASE + 0x02)
#define ESP_ERR_NVS_NO_FREE_PAGES (ESP_ERR_NVS_BASE + 0x0d)

const char* esp_err_to_name(esp_err_t code);

#ifdef __cplusplus
}
#endif
