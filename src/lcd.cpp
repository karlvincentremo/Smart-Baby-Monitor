// Onboard 240x240 ST7789 on the FSMC 8-bit bus (NE3, A18 = command/data).
// Pins follow the RT-Spark mapping: reset PD3, backlight PF9.
#include "lcd.h"
#include "aht21_probe.h"
#include "sensor_probe.h"
#include "wifi.h"
#include "net.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

#define LCD_CMD  (*(volatile uint8_t *)0x68000000)
#define LCD_DATA (*(volatile uint8_t *)0x68040000)

static const char CHARS[] = " %-.:0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const uint8_t FONT[][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, //  
    {0x18,0x19,0x02,0x04,0x08,0x13,0x03}, // %
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, // -
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, // .
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, // :
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // 0
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // 1
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, // 2
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, // 3
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // 4
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // 5
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // 6
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // 7
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // 8
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, // 9
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // A
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // B
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // C
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, // D
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // E
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, // F
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, // G
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // H
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, // I
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, // J
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // K
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, // L
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // M
    {0x11,0x11,0x19,0x15,0x13,0x11,0x11}, // N
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // O
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // P
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, // Q
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, // R
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, // S
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // T
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, // U
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, // V
    {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}, // W
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // X
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, // Y
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, // Z
};

static void Cmd(uint8_t c) { LCD_CMD = c; __DSB(); }
static void Data(uint8_t d) { LCD_DATA = d; __DSB(); }

static void Pins(GPIO_TypeDef *port, uint32_t pins, uint32_t mode)
{
    GPIO_InitTypeDef g = {};
    g.Pin = pins;
    g.Mode = mode;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF12_FSMC;
    HAL_GPIO_Init(port, &g);
}

static void Window(int x, int y, int w, int h)
{
    Cmd(0x2A);
    Data(0); Data(x); Data(0); Data(x + w - 1);
    Cmd(0x2B);
    Data(0); Data(y); Data(0); Data(y + h - 1);
    Cmd(0x2C);
}

static void Pixel(uint16_t color) { Data(color >> 8); Data(color & 0xFF); }

// One text row, padded to the full width so old characters are erased.
static void Line(int y, const char *text, uint16_t color)
{
    const int scale = 3, cell = 6 * scale, columns = 240 / cell;
    const int len = (int)strlen(text);
    Window(0, y, columns * cell, 8 * scale);
    for (int py = 0; py < 8 * scale; ++py)
        for (int col = 0; col < columns; ++col) {
            const char *f = col < len ? strchr(CHARS, text[col]) : nullptr;
            const uint8_t bits = (f && py / scale < 7) ? FONT[f - CHARS][py / scale] : 0;
            for (int px = 0; px < cell; ++px)
                Pixel((px / scale < 5 && (bits & (0x10 >> (px / scale)))) ? color : 0);
        }
}

static void Init()
{
    __HAL_RCC_FSMC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    Pins(GPIOD, GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_13 |
                GPIO_PIN_14 | GPIO_PIN_15, GPIO_MODE_AF_PP);
    Pins(GPIOE, GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10, GPIO_MODE_AF_PP);
    Pins(GPIOG, GPIO_PIN_10, GPIO_MODE_AF_PP);
    Pins(GPIOD, GPIO_PIN_3, GPIO_MODE_OUTPUT_PP);   // reset
    Pins(GPIOF, GPIO_PIN_9, GPIO_MODE_OUTPUT_PP);   // backlight

    // Bank 3: 8-bit SRAM, writes enabled, relaxed timing.
    FSMC_Bank1->BTCR[5] = (5u << 0) | (9u << 8);
    FSMC_Bank1->BTCR[4] = FSMC_BCR1_MBKEN | FSMC_BCR1_WREN | 0x80u;

    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_3, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(100));
    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_3, GPIO_PIN_SET);
    vTaskDelay(pdMS_TO_TICKS(120));
    Cmd(0x11);                 // sleep out
    vTaskDelay(pdMS_TO_TICKS(120));
    Cmd(0x36); Data(0x00);     // orientation
    Cmd(0x3A); Data(0x05);     // 16-bit color
    Cmd(0x21);                 // inversion on, needed by this panel
    Cmd(0x29);                 // display on

    Window(0, 0, 240, 240);
    for (int i = 0; i < 240 * 240; ++i) Pixel(0);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_9, GPIO_PIN_SET);
}

void LcdTask(void *)
{
    const uint16_t WHITE = 0xFFFF, GREEN = 0x07E0, RED = 0xF800, YELLOW = 0xFFE0;
    Init();
    Line(8, "BABY MONITOR", WHITE);
    uint32_t last_ok = 0, ok_tick = 0;
    char s[20];
    for (;;) {
        const uint32_t now = HAL_GetTick();
        if (g_http_ok != last_ok) { last_ok = g_http_ok; ok_tick = now; }

        const int32_t t = g_aht_temperature_centi_c;
        if (g_aht_sample_valid) {
            snprintf(s, sizeof(s), "TEMP %ld.%ld C", (long)(t / 100), (long)((t < 0 ? -t : t) % 100 / 10));
            Line(48, s, WHITE);
            snprintf(s, sizeof(s), "HUM  %lu %%", (unsigned long)(g_aht_humidity_centi_pct / 100));
            Line(78, s, WHITE);
        } else {
            Line(48, "TEMP FAULT", YELLOW);
            Line(78, "HUM  FAULT", YELLOW);
        }
        snprintf(s, sizeof(s), "LIGHT %lu", (unsigned long)g_ap3216c_als_raw);
        Line(108, s, WHITE);

        if (g_cry_tick && now - g_cry_tick < 10000) Line(148, "CRYING", RED);
        else if (g_aht_sample_valid && t >= 3300)   Line(148, "TOO HOT", RED);
        else if (g_ap3216c_object_near)             Line(148, "BLOCKED", YELLOW);
        else if (g_device_moved)                    Line(148, "MOVED", YELLOW);
        else                                        Line(148, "NORMAL", GREEN);

        const bool wifi = g_wifi_join == 1;
        Line(188, wifi ? "WIFI OK" : "WIFI DOWN", wifi ? GREEN : YELLOW);
        const bool server = wifi && ok_tick && now - ok_tick < 15000;
        Line(214, server ? "SERVER OK" : "NO SERVER", server ? GREEN : YELLOW);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
