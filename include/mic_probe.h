#pragma once
#include <stdint.h>
#include "stm32f4xx_hal.h"

// Watch these in the ST-LINK debugger.
extern volatile uint32_t g_mic_codec_ok;   // 1 = ES8388 accepted all writes
extern volatile uint32_t g_mic_error;      // 0 ok, 1 codec I2C, 2 clock, 3 I2S, 4 DMA start
extern volatile uint32_t g_mic_peak_left;  // 0..32768
extern volatile uint32_t g_mic_peak_right;
extern volatile uint32_t g_mic_blocks;     // must keep increasing

void Es8388InitAdc(I2C_HandleTypeDef *i2c); // call from the task that owns I2C2
void MicTask(void *);

// 1 second of 16 kHz mono audio from the left channel.
const uint32_t MIC_CLIP_SAMPLES = 16000;
void Mic_StartClip();
bool Mic_ClipBusy();           // recording, or waiting to be sent
const int16_t *Mic_Clip();     // nullptr until the clip is full
void Mic_ClipDone();