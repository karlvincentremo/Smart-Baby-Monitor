// Diagnostic only: ES8388 microphone level over I2S3 full duplex. NOT yet verified.
#include "mic_probe.h"
#include "FreeRTOS.h"
#include "task.h"

// If both peaks stay flat, change ONE of these at a time and rebuild.
#define MIC_SD_USE_PB4 1      // 0: data in on PC11, 1: data in on PB4
#define MIC_ADC_INPUT  0x00   // 0x00: LINPUT1/RINPUT1, 0x50: LINPUT2/RINPUT2

volatile uint32_t g_mic_codec_ok = 0, g_mic_error = 0, g_mic_blocks = 0;
volatile uint32_t g_mic_peak_left = 0, g_mic_peak_right = 0;

static I2S_HandleTypeDef s_i2s = {};
static DMA_HandleTypeDef s_tx = {}, s_rx = {};
static int16_t s_silence[1024];
static volatile int16_t s_samples[1024]; // interleaved L,R

static int16_t s_clip[MIC_CLIP_SAMPLES];
static volatile uint32_t s_filled = 0;
static volatile bool s_busy = false;

void Mic_StartClip() { if (!s_busy) { s_filled = 0; s_busy = true; } }
bool Mic_ClipBusy() { return s_busy; }
const int16_t *Mic_Clip() { return s_busy && s_filled == MIC_CLIP_SAMPLES ? s_clip : nullptr; }
void Mic_ClipDone() { s_busy = false; }

// Copies one half of the DMA buffer (256 stereo frames) into the clip.
static void Collect(int start)
{
    if (!s_busy) return;
    for (int i = start; i < start + 512 && s_filled < MIC_CLIP_SAMPLES; i += 2) {
        int32_t v = s_samples[i] * 4;          // fixed gain: the mic is quiet
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        s_clip[s_filled++] = (int16_t)v;
    }
}

void Es8388InitAdc(I2C_HandleTypeDef *i2c)
{
    static const uint8_t regs[][2] = {
        {0x19,0x04}, {0x01,0x50}, {0x02,0x00}, {0x08,0x00}, {0x04,0xC0},
        {0x00,0x12}, {0x09,0x88}, {0x0A,MIC_ADC_INPUT}, {0x0B,0x02},
        {0x0C,0x0C}, {0x0D,0x02}, {0x10,0x00}, {0x11,0x00}, {0x03,0x09},
                {0x2B,0x80}, {0x02,0xF0}, {0x02,0x00}};
    for (const auto &r : regs) {
        uint8_t value = r[1];
        if (HAL_I2C_Mem_Write(i2c, 0x10 << 1, r[0], I2C_MEMADD_SIZE_8BIT,
                              &value, 1, 50) != HAL_OK) {
            g_mic_error = 1;
            return;
        }
    }
    g_mic_codec_ok = 1;
}

static void Pin(GPIO_TypeDef *port, uint32_t pin, uint32_t af)
{
    GPIO_InitTypeDef g = {};
    g.Pin = pin;
    g.Mode = GPIO_MODE_AF_PP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = af;
    HAL_GPIO_Init(port, &g);
}

static bool InitDma(DMA_HandleTypeDef &d, DMA_Stream_TypeDef *stream,
                    uint32_t channel, uint32_t direction)
{
    d.Instance = stream;
    d.Init.Channel = channel;
    d.Init.Direction = direction;
    d.Init.PeriphInc = DMA_PINC_DISABLE;
    d.Init.MemInc = DMA_MINC_ENABLE;
    d.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    d.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    d.Init.Mode = DMA_CIRCULAR;
    d.Init.Priority = DMA_PRIORITY_HIGH;
    d.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    return HAL_DMA_Init(&d) == HAL_OK;
}

static uint32_t StartI2S()
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_SPI3_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    RCC_PeriphCLKInitTypeDef clk = {};
    clk.PeriphClockSelection = RCC_PERIPHCLK_I2S;
    clk.PLLI2S.PLLI2SN = 213;   // 16 kHz with MCLK; assumes HSI and PLLM=16
    clk.PLLI2S.PLLI2SR = 2;
    if (HAL_RCCEx_PeriphCLKConfig(&clk) != HAL_OK) return 2;

    Pin(GPIOC, GPIO_PIN_7, GPIO_AF6_SPI3);   // MCLK
    Pin(GPIOA, GPIO_PIN_15, GPIO_AF6_SPI3);  // WS
    Pin(GPIOB, GPIO_PIN_3, GPIO_AF6_SPI3);   // CK
    Pin(GPIOB, GPIO_PIN_5, GPIO_AF6_SPI3);   // data to codec
#if MIC_SD_USE_PB4
    Pin(GPIOB, GPIO_PIN_4, GPIO_AF7_I2S3ext);
#else
    Pin(GPIOC, GPIO_PIN_11, GPIO_AF5_I2S3ext);
#endif

    s_i2s.Instance = SPI3;
    s_i2s.Init.Mode = I2S_MODE_MASTER_TX;
    s_i2s.Init.Standard = I2S_STANDARD_PHILIPS;
    s_i2s.Init.DataFormat = I2S_DATAFORMAT_16B;
    s_i2s.Init.MCLKOutput = I2S_MCLKOUTPUT_ENABLE;
    s_i2s.Init.AudioFreq = I2S_AUDIOFREQ_16K;
    s_i2s.Init.CPOL = I2S_CPOL_LOW;
    s_i2s.Init.ClockSource = I2S_CLOCK_PLL;
    s_i2s.Init.FullDuplexMode = I2S_FULLDUPLEXMODE_ENABLE;
    if (HAL_I2S_Init(&s_i2s) != HAL_OK) return 3;

    if (!InitDma(s_tx, DMA1_Stream5, DMA_CHANNEL_0, DMA_MEMORY_TO_PERIPH) ||
        !InitDma(s_rx, DMA1_Stream2, DMA_CHANNEL_2, DMA_PERIPH_TO_MEMORY)) return 4;
    __HAL_LINKDMA(&s_i2s, hdmatx, s_tx);
    __HAL_LINKDMA(&s_i2s, hdmarx, s_rx);
    HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 6, 0);
    HAL_NVIC_SetPriority(DMA1_Stream2_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream5_IRQn);
    HAL_NVIC_EnableIRQ(DMA1_Stream2_IRQn);

    return HAL_I2SEx_TransmitReceive_DMA(&s_i2s, (uint16_t *)s_silence,
               (uint16_t *)s_samples, 1024) == HAL_OK ? 0 : 4;
}

extern "C" void DMA1_Stream5_IRQHandler(void) { HAL_DMA_IRQHandler(&s_tx); }
extern "C" void DMA1_Stream2_IRQHandler(void)
{
    if (__HAL_DMA_GET_FLAG(&s_rx, DMA_FLAG_HTIF2_6)) Collect(0);
    if (__HAL_DMA_GET_FLAG(&s_rx, DMA_FLAG_TCIF2_6)) { Collect(512); ++g_mic_blocks; }
    HAL_DMA_IRQHandler(&s_rx);
}
volatile uint32_t g_probe_pc11 = 9, g_probe_pb4 = 9;
// 0 = not driven, 1 = toggling, 2 = held low, 3 = held high
static uint32_t Probe(GPIO_TypeDef *port, uint32_t pin)
{
    uint32_t high[2] = {0, 0};
    for (int p = 0; p < 2; ++p) {
        GPIO_InitTypeDef g = {};
        g.Pin = pin;
        g.Mode = GPIO_MODE_INPUT;
        g.Pull = p ? GPIO_PULLUP : GPIO_PULLDOWN;
        HAL_GPIO_Init(port, &g);
        vTaskDelay(pdMS_TO_TICKS(10));
        for (int i = 0; i < 20000; ++i)
            if (HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_SET) ++high[p];
    }
    if (high[0] == 0 && high[1] == 20000) return 0;
    if (high[0] == 0 && high[1] == 0) return 2;
    if (high[0] == 20000 && high[1] == 20000) return 3;
    return 1;
}
void MicTask(void *)
{
    while (!g_mic_codec_ok && !g_mic_error) vTaskDelay(pdMS_TO_TICKS(50));
    if (!g_mic_error) g_mic_error = StartI2S();
        vTaskDelay(pdMS_TO_TICKS(500));
    g_probe_pc11 = Probe(GPIOC, GPIO_PIN_11);
    g_probe_pb4 = Probe(GPIOB, GPIO_PIN_4);
#if MIC_SD_USE_PB4
    Pin(GPIOB, GPIO_PIN_4, GPIO_AF7_I2S3ext);
#else
    Pin(GPIOC, GPIO_PIN_11, GPIO_AF5_I2S3ext);
#endif
    for (;;) {
        uint32_t peak[2] = {0, 0};
        for (int i = 0; i < 1024; ++i) {
            const int32_t v = s_samples[i];
            const uint32_t a = (uint32_t)(v < 0 ? -v : v);
            if (a > peak[i & 1]) peak[i & 1] = a;
        }
        g_mic_peak_left = peak[0];
        g_mic_peak_right = peak[1];
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}