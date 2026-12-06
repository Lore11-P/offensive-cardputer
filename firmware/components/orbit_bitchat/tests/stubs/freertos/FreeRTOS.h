#pragma once
// Host stub: FreeRTOS critical sections become no-ops (single threaded).

#ifdef __cplusplus
extern "C" {
#endif

typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(mux) ((void)(mux))
#define portEXIT_CRITICAL(mux) ((void)(mux))

#ifdef __cplusplus
}
#endif
