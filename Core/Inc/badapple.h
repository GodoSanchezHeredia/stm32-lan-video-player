#ifndef BADAPPLE_H
#define BADAPPLE_H

#include <stdint.h>

#define BADAPPLE_WIDTH 480U
#define BADAPPLE_HEIGHT 272U
#define BADAPPLE_PIXELS (BADAPPLE_WIDTH * BADAPPLE_HEIGHT)
#define BADAPPLE_MONO_BYTES (BADAPPLE_PIXELS / 8U)
#define BADAPPLE_COLOR_BYTES BADAPPLE_PIXELS
#define BADAPPLE_AUDIO_SAMPLES 1470U
#define BADAPPLE_PCM_BYTES (BADAPPLE_AUDIO_SAMPLES * 2U * sizeof(int16_t))
#define BADAPPLE_MAX_BLOCK_BYTES (BADAPPLE_COLOR_BYTES + BADAPPLE_PCM_BYTES)
#define BADAPPLE_SDRAM_BASE 0xC0000000UL
#define BADAPPLE_DMA_BASE 0x20040000UL
#define BADAPPLE_DMA_DATA __attribute__((section(".badapple_dma"), aligned(32)))

typedef struct {
    uint32_t link_up;
    uint32_t sessions;
    uint32_t received_blocks;
    uint32_t dropped_partial_bytes;
    uint32_t queued_blocks;
    uint32_t dma_stereo_samples;
    uint32_t played_blocks;
    uint32_t displayed_frames;
    uint32_t audio_underruns;
    uint32_t video_misses;
    uint32_t audio_dma_errors;
    uint32_t audio_rebuffers;
} BadAppleStats;

extern volatile BadAppleStats badapple_stats;

void BadApple_Init(void);
void BadApple_Poll(void);

#endif
