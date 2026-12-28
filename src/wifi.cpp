// RW007 Wi-Fi: boot the module and join an access point over SPI2.
// Protocol adapted from the RW007 driver at https://github.com/andelf/rw007
// (itself based on the RT-Thread rw007 driver).
#include "wifi.h"
#include "wifi_config.h"
#include "net.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

volatile uint32_t g_wifi_ready = 0, g_wifi_join = 0, g_wifi_event = 0;
volatile int32_t g_wifi_result = -99;
volatile uint32_t g_wifi_packets = 0, g_wifi_errors = 0;

enum { TYPE_ETH = 1, TYPE_CMD = 4, TYPE_RESP = 5, TYPE_EVENT = 6 };
enum { CMD_INIT = 0, CMD_MAC = 2, CMD_JOIN = 7 };
static uint8_t s_mac[6];
static bool s_have_mac = false;

static SPI_HandleTypeDef s_spi = {};
static uint8_t s_tx[1536], s_rx[1536];
static uint16_t s_seq = 0;

static void Cs(bool selected)
{
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_10, selected ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

static void Put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t Get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

static void WaitIntLow()
{
    for (int i = 0; i < 100 && HAL_GPIO_ReadPin(GPIOG, GPIO_PIN_11) == GPIO_PIN_SET; ++i)
        vTaskDelay(1);
}

// Sends the 16-byte request and reads the 16-byte reply. CS stays low.
static bool Header(uint8_t phase, uint16_t m2s, uint8_t *reply)
{
    uint8_t req[16] = {};
    req[1] = (uint8_t)((phase << 4) | 1);
    memcpy(&req[4], &s_seq, 2);
    memcpy(&req[6], &m2s, 2);
    Put32(&req[8], 0x67452301);
    Put32(&req[12], 0xEFCDAB89);
    Cs(true);
    vTaskDelay(2);
    return HAL_SPI_TransmitReceive(&s_spi, req, reply, 16, 100) == HAL_OK &&
           Get32(&reply[8]) == 0x98BADCFE && Get32(&reply[12]) == 0x10325476;
}

// Exchanges one packet each way. Returns bytes received, or -1 on error.
static int Transfer(const uint8_t *data, uint16_t len, uint32_t type)
{
    uint8_t reply[16] = {};
    const uint16_t m2s = len ? (uint16_t)(len + 8) : 0;
    if (++s_seq >= 65534) s_seq = 1;

    bool ok = Header(1, m2s, reply) && (reply[1] >> 4) == 3;
    Cs(false);
    if (!ok) { ++g_wifi_errors; return -1; }
    WaitIntLow();

    uint16_t seq = 0, s2m = 0;
    ok = Header(2, m2s, reply) && (reply[1] >> 4) == 4;
    memcpy(&seq, &reply[4], 2);
    memcpy(&s2m, &reply[6], 2);
    const uint32_t n = ((m2s > s2m ? m2s : s2m) + 3u) & ~3u;
    if (!ok || seq != s_seq || n > sizeof(s_rx)) { Cs(false); ++g_wifi_errors; return -1; }

    memset(s_tx, 0, sizeof(s_tx));
    if (len) {
        Put32(&s_tx[0], len);
        Put32(&s_tx[4], type);
        memcpy(&s_tx[8], data, len);
    }
    if (n) HAL_SPI_TransmitReceive(&s_spi, s_tx, s_rx, (uint16_t)n, 200);
    Cs(false);
    WaitIntLow();
    return s2m;
}

// Handles whatever the last transfer brought back.
static void HandlePacket(int got)
{
    if (got < 12) return;
    ++g_wifi_packets;
    const uint32_t type = Get32(&s_rx[4]);
    if (type == TYPE_ETH) {
        const uint32_t len = Get32(&s_rx[0]);
        if (s_have_mac && len >= 14 && len <= 1514 && len + 8 <= (uint32_t)got)
            Net_Input(&s_rx[8], (uint16_t)len);
    } else if (type == TYPE_RESP && got >= 26 && Get32(&s_rx[8]) == CMD_MAC) {
        memcpy(s_mac, &s_rx[20], 6);
        s_have_mac = true;
    } else if (type == TYPE_EVENT) {
        const uint32_t event = Get32(&s_rx[8]);
        if (event >= 1 && event <= 3) {
            g_wifi_event = event;
            g_wifi_join = event == 1 ? 1 : 2;
        }
    } else if (type == TYPE_RESP && got >= 20 && Get32(&s_rx[8]) == CMD_JOIN) {
        g_wifi_result = (int32_t)Get32(&s_rx[16]);
    }
}

static void Command(uint32_t cmd, const uint8_t *params, uint16_t len)
{
    uint8_t packet[100] = {};
    Put32(&packet[0], cmd);
    Put32(&packet[4], len);
    if (len) memcpy(&packet[8], params, len);
    HandlePacket(Transfer(packet, (uint16_t)(len + 8), TYPE_CMD));
}

static void Join(uint32_t security)
{
    uint8_t p[92] = {};
    const size_t ssid = strnlen(WIFI_SSID, 32), pass = strnlen(WIFI_PASSWORD, 32);
    Put32(&p[0], security);
    Put32(&p[4], 1);                    // 2.4 GHz
    p[16] = (uint8_t)ssid;
    memcpy(&p[17], WIFI_SSID, ssid);
    memset(&p[50], 0xFF, 6);            // any access point
    memcpy(&p[60], WIFI_PASSWORD, pass);
    Command(CMD_JOIN, p, sizeof(p));
}

static void StartModule()
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_SPI2_CLK_ENABLE();

    GPIO_InitTypeDef g = {};
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pin = GPIO_PIN_12 | GPIO_PIN_13;   // flash CS, BOOT0
    HAL_GPIO_Init(GPIOB, &g);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_12 | GPIO_PIN_13, GPIO_PIN_SET);
    g.Pin = GPIO_PIN_10;                 // BOOT1 / CS
    HAL_GPIO_Init(GPIOF, &g);
    Cs(true);
    g.Pin = GPIO_PIN_15;                 // module reset
    HAL_GPIO_Init(GPIOG, &g);
    g.Pin = GPIO_PIN_11;                 // module INT / ready
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLDOWN;
    HAL_GPIO_Init(GPIOG, &g);

    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_15, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(100));
    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_15, GPIO_PIN_SET);

    g_wifi_ready = 2;
    for (int i = 0; i < 600 && g_wifi_ready != 1; ++i) {
        if (HAL_GPIO_ReadPin(GPIOG, GPIO_PIN_11) == GPIO_PIN_SET) g_wifi_ready = 1;
        else vTaskDelay(pdMS_TO_TICKS(5));
    }
    vTaskDelay(pdMS_TO_TICKS(1000));

    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF5_SPI2;
    g.Pin = GPIO_PIN_13;                 // SCK
    HAL_GPIO_Init(GPIOB, &g);
    g.Pin = GPIO_PIN_2 | GPIO_PIN_3;     // MISO, MOSI
    HAL_GPIO_Init(GPIOC, &g);
    Cs(false);

    s_spi.Instance = SPI2;
    s_spi.Init.Mode = SPI_MODE_MASTER;
    s_spi.Init.NSS = SPI_NSS_SOFT;
    s_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;
    HAL_SPI_Init(&s_spi);
}

void WifiTask(void *)
{
    StartModule();
    Command(CMD_INIT, nullptr, 0);
    vTaskDelay(pdMS_TO_TICKS(500));

    while (!s_have_mac) {               // the network stack needs the MAC
        Command(CMD_MAC, nullptr, 0);
        for (int i = 0; i < 10 && !s_have_mac; ++i) {
            vTaskDelay(pdMS_TO_TICKS(100));
            HandlePacket(Transfer(nullptr, 0, 0));
        }
    }
    Net_Start(s_mac);

    // WPA2-AES: RT-Thread's value first, then the one the Rust driver uses.
    const uint32_t security[2] = {0x00400004, 3};
    for (uint32_t attempt = 0;; ++attempt) {
        g_wifi_join = 0;
        Join(security[attempt % 2]);
        for (int i = 0; i < 150 && g_wifi_join == 0; ++i) {   // about 15 s
            vTaskDelay(pdMS_TO_TICKS(100));
            HandlePacket(Transfer(nullptr, 0, 0));
        }
        if (g_wifi_join == 1) Net_Link(true);
        while (g_wifi_join == 1) {       // move packets until the link drops
            Net_Poll();
            const uint8_t *frame = nullptr;
            const uint16_t len = Net_NextFrame(&frame);
            HandlePacket(Transfer(frame, len, len ? TYPE_ETH : 0));
            if (len) Net_FrameSent();
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        Net_Link(false);
        g_wifi_join = 2;
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}
