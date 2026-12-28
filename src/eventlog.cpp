#include "eventlog.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

volatile uint32_t g_log_count = 0;
volatile uint32_t g_log_date = 0, g_log_time = 0, g_log_kind = 9; // newest entry

static uint32_t Bcd(int v) { return ((v / 10) << 4) | (v % 10); }

static void Show()
{
    volatile uint32_t *b = &RTC->BKP0R;
    g_log_count = b[1];
    if (!b[1]) return;
    const uint32_t i = 2 + ((b[1] - 1) % 9) * 2;
    g_log_date = b[i] & 0xFF1F3F;            // 0xYYMMDD
    g_log_time = b[i + 1] & 0x3FFFFF;        // 0xHHMMSS (UTC)
    g_log_kind = b[i] >> 24;
}

void EventLog_Init()
{
    __HAL_RCC_PWR_CLK_ENABLE();
    PWR->CR |= PWR_CR_DBP;
    RCC->CSR |= RCC_CSR_LSION;
    while (!(RCC->CSR & RCC_CSR_LSIRDY)) {}
    if (!(RCC->BDCR & RCC_BDCR_RTCEN))
        RCC->BDCR |= RCC_BDCR_RTCSEL_1 | RCC_BDCR_RTCEN;
    volatile uint32_t *b = &RTC->BKP0R;
    if (b[0] != 0xBABE0001) { b[1] = 0; b[0] = 0xBABE0001; }
    Show();
}

void EventLog_Add(uint32_t kind)
{
    taskENTER_CRITICAL();
    volatile uint32_t *b = &RTC->BKP0R;
    const uint32_t i = 2 + (b[1] % 9) * 2;
    const uint32_t time = RTC->TR;           // read time first, then date
    const uint32_t date = RTC->DR;
    b[i] = (date & 0xFFFFFF) | (kind << 24);
    b[i + 1] = time;
    b[1] = b[1] + 1;
    Show();
    taskEXIT_CRITICAL();
}

void EventLog_Sync(const char *reply)
{
    static bool done = false;
    const char *p = strstr(reply, "Date: ");
    int d, y, h, m, s;
    char mon[4];
    if (done || !p || sscanf(p, "Date: %*3s, %d %3s %d %d:%d:%d",
                             &d, mon, &y, &h, &m, &s) != 6) return;
    const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *f = strstr(months, mon);
    if (!f) return;
    RTC->WPR = 0xCA; RTC->WPR = 0x53;
    RTC->ISR |= RTC_ISR_INIT;
    while (!(RTC->ISR & RTC_ISR_INITF)) {}
    RTC->TR = (Bcd(h) << 16) | (Bcd(m) << 8) | Bcd(s);
    RTC->DR = (Bcd(y % 100) << 16) | (1u << 13) |
              (Bcd((f - months) / 3 + 1) << 8) | Bcd(d);
    RTC->ISR &= ~RTC_ISR_INIT;
    RTC->WPR = 0xFF;
    done = true;
}