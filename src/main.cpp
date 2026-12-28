// BCA182 Project 1: Smart Baby Monitoring System (FreeRTOS + STM32Cube HAL).
#include <stdint.h>
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include "sensor_probe.h"
#include "aht21_probe.h"
#include "mic_probe.h"
#include <stdio.h>

volatile uint32_t g_led_count = 0;
volatile uint32_t g_health_count = 0;
volatile uint32_t g_diag_count = 0;
volatile uint32_t g_last_hal_tick = 0;
volatile uint32_t g_free_heap_bytes = 0;
volatile uint32_t g_min_ever_free_heap_bytes = 0;
volatile uint32_t g_led_stack_free_words = 0;
volatile uint32_t g_boot_error = 0;

static TaskHandle_t g_led_handle = nullptr;

static void LEDTask(void *)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef buz = {};
    buz.Pin = GPIO_PIN_0;
    buz.Mode = GPIO_MODE_OUTPUT_PP;
    HAL_GPIO_Init(GPIOB, &buz);
    for (int i = 0; i < 400; ++i) {   // short beep at startup
        HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_0);
        vTaskDelay(1);
    }
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        HAL_GPIO_TogglePin(GPIOF, GPIO_PIN_12);
        ++g_led_count;
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(500));
    }
}

static void HealthTask(void *)
{
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        ++g_health_count;
        g_last_hal_tick = HAL_GetTick();
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(1000));
    }
}

static void DiagnosticsTask(void *)
{
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        ++g_diag_count;
        g_free_heap_bytes = (uint32_t)xPortGetFreeHeapSize();
        g_min_ever_free_heap_bytes = (uint32_t)xPortGetMinimumEverFreeHeapSize();
        if (g_led_handle != nullptr) {
            g_led_stack_free_words = (uint32_t)uxTaskGetStackHighWaterMark(g_led_handle);
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(2000));
    }
}

extern "C" void vApplicationStackOverflowHook(TaskHandle_t, char *)
{
    taskDISABLE_INTERRUPTS();
    g_boot_error = 5;
    for (;;) {}
}

extern "C" void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    g_boot_error = 6;
    for (;;) {}
}

static void ButtonTask(void *)
{
    const int32_t LIMIT = 3300;    // 33.00 C
    __HAL_RCC_GPIOC_CLK_ENABLE();
    GPIO_InitTypeDef key = {};
    key.Pin = GPIO_PIN_5;          // UP button
    key.Mode = GPIO_MODE_INPUT;
    key.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOC, &key);
    bool muted = false;
    for (;;) {
        const bool hot = g_aht_sample_count > 0 &&
                         g_aht_temperature_centi_c >= LIMIT;
        if (!hot) muted = false;
        if (HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_5) == GPIO_PIN_RESET) muted = true;
        if (hot && !muted)
            HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_0);
        vTaskDelay(1);
    }
}

static void TelemetryTask(void *)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    GPIO_InitTypeDef tx = {};
    tx.Pin = GPIO_PIN_9;
    tx.Mode = GPIO_MODE_AF_PP;
    tx.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(GPIOA, &tx);
    static UART_HandleTypeDef uart = {};
    uart.Instance = USART1;
    uart.Init.BaudRate = 115200;
    uart.Init.Mode = UART_MODE_TX;
    HAL_UART_Init(&uart);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        if (!g_aht_sample_valid) continue;
        char line[96];
        const int n = snprintf(line, sizeof(line), "%ld,%lu,%lu,%lu\n",
            (long)g_aht_temperature_centi_c, (unsigned long)g_aht_humidity_centi_pct,
            (unsigned long)g_ap3216c_als_raw, (unsigned long)g_ap3216c_ps_raw);
        HAL_UART_Transmit(&uart, (uint8_t *)line, n, 100);
    }
}

volatile uint32_t g_wifi_ready = 0;   // 1 = module ready, 2 = no reply
volatile uint32_t g_wifi_spi = 0;     // 1 = valid reply, 2 = bad reply
volatile uint32_t g_wifi_tries = 0;
volatile uint32_t g_wifi_hal = 9;     // 0 = SPI transfer OK
volatile uint8_t g_wifi_rx[16] = {};  // last reply from the module

static void WifiTask(void *)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    GPIO_InitTypeDef g = {};
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pin = GPIO_PIN_12 | GPIO_PIN_13;   // flash CS, BOOT0
    HAL_GPIO_Init(GPIOB, &g);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_12 | GPIO_PIN_13, GPIO_PIN_SET);
    g.Pin = GPIO_PIN_10;                 // BOOT1 / CS
    HAL_GPIO_Init(GPIOF, &g);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_10, GPIO_PIN_RESET);
    g.Pin = GPIO_PIN_15;                 // module reset
    HAL_GPIO_Init(GPIOG, &g);
    g.Pin = GPIO_PIN_11;                 // module ready signal
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLDOWN;
    HAL_GPIO_Init(GPIOG, &g);

    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_15, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(100));
    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_15, GPIO_PIN_SET);

    g_wifi_ready = 2;
    for (int i = 0; i < 600; ++i) {      // wait up to about 3 s
        if (HAL_GPIO_ReadPin(GPIOG, GPIO_PIN_11) == GPIO_PIN_SET) {
            g_wifi_ready = 1;
            break;
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (g_wifi_ready == 1) {
        vTaskDelay(pdMS_TO_TICKS(1000));   // give the module time to boot
        __HAL_RCC_GPIOC_CLK_ENABLE();
        __HAL_RCC_SPI2_CLK_ENABLE();
        g.Mode = GPIO_MODE_AF_PP;
        g.Pull = GPIO_NOPULL;
        g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
        g.Alternate = GPIO_AF5_SPI2;
        g.Pin = GPIO_PIN_13;                // SCK
        HAL_GPIO_Init(GPIOB, &g);
        g.Pin = GPIO_PIN_2 | GPIO_PIN_3;    // MISO, MOSI
        HAL_GPIO_Init(GPIOC, &g);

        static SPI_HandleTypeDef spi = {};
        spi.Instance = SPI2;
        spi.Init.Mode = SPI_MODE_MASTER;
        spi.Init.NSS = SPI_NSS_SOFT;
        spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;
        HAL_SPI_Init(&spi);

        uint8_t tx[16] = {0x00,0x11,0,0, 0x01,0,0,0,
                          0x01,0x23,0x45,0x67, 0x89,0xAB,0xCD,0xEF};
        HAL_GPIO_WritePin(GPIOF, GPIO_PIN_10, GPIO_PIN_SET);
        vTaskDelay(pdMS_TO_TICKS(10));

        for (int attempt = 1; attempt <= 10 && g_wifi_spi != 1; ++attempt) {
            uint8_t rx[16] = {};
            HAL_GPIO_WritePin(GPIOF, GPIO_PIN_10, GPIO_PIN_RESET);
            vTaskDelay(pdMS_TO_TICKS(3));
            g_wifi_hal = HAL_SPI_TransmitReceive(&spi, tx, rx, 16, 1000);
            HAL_GPIO_WritePin(GPIOF, GPIO_PIN_10, GPIO_PIN_SET);

            for (int i = 0; i < 16; ++i) g_wifi_rx[i] = rx[i];
            const bool ok = (rx[1] >> 4) == 3 && rx[8] == 0xFE && rx[9] == 0xDC &&
                            rx[10] == 0xBA && rx[11] == 0x98;
            g_wifi_tries = attempt;
            g_wifi_spi = ok ? 1 : 2;
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
    vTaskDelete(nullptr);
}

int main(void)
{
    HAL_Init();
    HAL_NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_4);

    __HAL_RCC_GPIOF_CLK_ENABLE();
    GPIO_InitTypeDef gpio = {};
    gpio.Pin = GPIO_PIN_12;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOF, &gpio);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_12, GPIO_PIN_SET);

    if (xTaskCreate(LEDTask, "LED", 192, nullptr, 2, &g_led_handle) != pdPASS) {
        g_boot_error = 1;
        for (;;) {}
    }
    if (xTaskCreate(HealthTask, "Health", 192, nullptr, 1, nullptr) != pdPASS) {
        g_boot_error = 2;
        for (;;) {}
    }
    if (xTaskCreate(DiagnosticsTask, "Diagnostics", 256, nullptr, 1, nullptr) != pdPASS) {
        g_boot_error = 3;
        for (;;) {}
    }

    if (xTaskCreate(SensorProbeTask, "SensorProbe", 384, nullptr, 1, nullptr) != pdPASS) {
        g_boot_error = 7;
        for (;;) {}
    }

    if (xTaskCreate(Aht21Task, "AHT21", 384, nullptr, 1, nullptr) != pdPASS) {
        g_boot_error = 8;
        for (;;) {}
    }
    if (xTaskCreate(MicTask, "Mic", 384, nullptr, 1, nullptr) != pdPASS) {
        g_boot_error = 9;
        for (;;) {}
    }

    if (xTaskCreate(ButtonTask, "Button", 192, nullptr, 1, nullptr) != pdPASS) {
        g_boot_error = 10;
        for (;;) {}
    }

    if (xTaskCreate(TelemetryTask, "Telemetry", 384, nullptr, 1, nullptr) != pdPASS) {
        g_boot_error = 11;
        for (;;) {}
    }
    if (xTaskCreate(WifiTask, "WiFi", 512, nullptr, 1, nullptr) != pdPASS) {
        g_boot_error = 12;
        for (;;) {}
    }
    vTaskStartScheduler();

    g_boot_error = 4;  // The scheduler should never return.
    for (;;) {}
}

extern "C" void xPortSysTickHandler(void);

// HAL's 1 ms timer must continue even before FreeRTOS starts.
// FreeRTOS's Cortex-M4F port owns SVC and PendSV handlers.
extern "C" void SysTick_Handler(void)
{
    HAL_IncTick();

    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        xPortSysTickHandler();
    }
}