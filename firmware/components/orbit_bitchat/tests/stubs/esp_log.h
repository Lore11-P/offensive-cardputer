#pragma once
// Host stub: ESP_LOGx are dropped, so a failing parse does not spam the output.

#include "esp_err.h"

#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGD(tag, ...) ((void)(tag))
