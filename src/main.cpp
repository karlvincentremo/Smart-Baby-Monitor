    // BCA182 Project 1: Smart Baby Monitoring System (FreeRTOS + STM32Cube HAL).
    #include <stdint.h>
    #include "stm32f4xx_hal.h"
    #include "FreeRTOS.h"
    #include "task.h"
    #include "sensor_probe.h"
    #include "aht21_probe.h"
    #include "mic_probe.h"
    #include "wifi.h"
    #include "net.h"
    #include "lcd.h"
    #include <stdio.h>
    #include "eventlog.h"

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
        // Onboard LEDs, active low: PF12 red, PF11 blue.
        GPIO_InitTypeDef led = {};
        led.Pin = GPIO_PIN_11 | GPIO_PIN_12;
        led.Mode = GPIO_MODE_OUTPUT_PP;
        HAL_GPIO_Init(GPIOF, &led);
        TickType_t wake = xTaskGetTickCount();
        for (;;) {
            const uint32_t now = HAL_GetTick();
            const bool alert = (g_cry_tick && now - g_cry_tick < 10000) ||
                            (g_aht_sample_count > 0 && g_aht_temperature_centi_c >= 3300);
            const bool fault = g_wifi_join != 1 || g_aht_sample_count == 0 ||
                            g_device_moved || g_ap3216c_object_near;
            bool red = false, blue = false;
            if (alert)      red = (now / 200) % 2;          // alert: fast red
            else if (fault) { red = (now / 500) % 2; blue = !red; }  // fault: red/blue
            else            blue = (now % 2000) < 100;      // normal: short blue blink
            HAL_GPIO_WritePin(GPIOF, GPIO_PIN_12, red ? GPIO_PIN_RESET : GPIO_PIN_SET);
            HAL_GPIO_WritePin(GPIOF, GPIO_PIN_11, blue ? GPIO_PIN_RESET : GPIO_PIN_SET);
            ++g_led_count;
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(100));
        }
    }

    extern volatile uint32_t g_sensor_probe_count;
    extern volatile uint32_t g_aht_probe_count;

    static void HealthTask(void *)
    {
        // Restarts the board if the sensor tasks stop for about 8 s or more.
        static IWDG_HandleTypeDef dog = {};
        dog.Instance = IWDG;
        dog.Init.Prescaler = IWDG_PRESCALER_256;
        dog.Init.Reload = 1000;
        __HAL_DBGMCU_FREEZE_IWDG();      // do not reset while the debugger is paused
        HAL_IWDG_Init(&dog);

        uint32_t sensor = 0, aht = 0, sensor_tick = 0, aht_tick = 0;
        TickType_t wake = xTaskGetTickCount();
        for (;;) {
            ++g_health_count;
            const uint32_t now = HAL_GetTick();
            g_last_hal_tick = now;
            if (g_sensor_probe_count != sensor) { sensor = g_sensor_probe_count; sensor_tick = now; }
            if (g_aht_probe_count != aht) { aht = g_aht_probe_count; aht_tick = now; }
            if (now - sensor_tick < 10000 && now - aht_tick < 10000)
                HAL_IWDG_Refresh(&dog);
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
        uint32_t mute_tick = 0;
        bool was_hot = false, was_moved = false, was_blocked = false;
        for (;;) {
            const bool hot = g_aht_sample_count > 0 &&
                            g_aht_temperature_centi_c >= LIMIT;
            if (!hot) muted = false;
            const bool moved = g_device_moved, blocked = g_ap3216c_object_near;
            if (hot && !was_hot) Net_QueueEvent(EV_HOT);
            if (moved && !was_moved) Net_QueueEvent(EV_MOVED);
            if (blocked && !was_blocked) Net_QueueEvent(EV_BLOCKED);
            was_hot = hot; was_moved = moved; was_blocked = blocked;
            const uint32_t now = HAL_GetTick();
            if (HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_5) == GPIO_PIN_RESET) {
                muted = true;          // temperature alarm
                mute_tick = now;       // cry alarm: silent for 30 s
                g_tilt_reset = 1;      // accept the current position
            }
            if (mute_tick && now - mute_tick < 30000) g_cry_tick = 0;
            const bool cry = g_cry_tick && now - g_cry_tick < 10000;
            // cry = beeping, temperature = continuous tone
            if ((cry && (now / 200) % 2 == 0) || (hot && !muted))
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

    int main(void)
    {
                HAL_Init();
        EventLog_Init();
        HAL_NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_4);
        Net_Init();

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
        if (xTaskCreate(WifiTask, "WiFi", 1024, nullptr, 1, nullptr) != pdPASS) {
            g_boot_error = 12;
            for (;;) {}
        }
        if (xTaskCreate(LcdTask, "LCD", 512, nullptr, 1, nullptr) != pdPASS) {
            g_boot_error = 13;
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
