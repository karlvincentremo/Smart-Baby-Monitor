#pragma once
#include <stdint.h>
void EventLog_Init();
void EventLog_Add(uint32_t kind);           // 0 hot, 1 moved, 2 blocked, 3 cry
void EventLog_Sync(const char *http_reply); // sets the clock from the server