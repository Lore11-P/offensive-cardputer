#pragma once
// Host stub: monotonic uptime in microseconds, defined in protocol_host.cpp.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int64_t esp_timer_get_time(void);

#ifdef __cplusplus
}
#endif
