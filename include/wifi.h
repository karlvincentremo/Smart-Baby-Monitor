#pragma once
#include <stdint.h>

// Watch these in the ST-LINK debugger.
extern volatile uint32_t g_wifi_ready;    // 1 = module booted, 2 = no signal
extern volatile uint32_t g_wifi_join;     // 0 = trying, 1 = connected, 2 = failed
extern volatile uint32_t g_wifi_event;    // last event: 1 connected, 2 failed, 3 lost
extern volatile int32_t  g_wifi_result;   // last join reply, 0 = accepted
extern volatile uint32_t g_wifi_packets;  // packets received from the module
extern volatile uint32_t g_wifi_errors;   // bad SPI replies

void WifiTask(void *);