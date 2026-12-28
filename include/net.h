#pragma once
#include <stdint.h>

// Watch these in the ST-LINK debugger.
extern volatile uint8_t  g_ip[4];        // board address from DHCP
extern volatile uint32_t g_http_status;  // last server reply, 200 = OK
extern volatile uint32_t g_http_ok;      // readings accepted so far

extern volatile uint32_t g_cry_tick;   // HAL tick of the last confirmed cry, 0 = none

// Board events wait in a FreeRTOS queue until the server accepts them.
enum { EV_HOT, EV_MOVED, EV_BLOCKED };
void Net_Init();                        // call before the scheduler starts
void Net_QueueEvent(uint32_t kind);     // safe from any task

void Net_Start(const uint8_t mac[6]);
void Net_Link(bool up);
void Net_Input(const uint8_t *frame, uint16_t len);
void Net_Poll();
uint16_t Net_NextFrame(const uint8_t **frame);  // 0 = nothing to send
void Net_FrameSent();