#ifndef MEDIA_PLAYER_H
#define MEDIA_PLAYER_H

#include <stdint.h>

#define MEDIA_PLAYER_WIDTH 480U
#define MEDIA_PLAYER_HEIGHT 272U
#define MEDIA_PLAYER_PIXELS (MEDIA_PLAYER_WIDTH * MEDIA_PLAYER_HEIGHT)
#define MEDIA_PLAYER_MONO_BYTES (MEDIA_PLAYER_PIXELS / 8U)
#define MEDIA_PLAYER_COLOR_BYTES MEDIA_PLAYER_PIXELS
#define MEDIA_PLAYER_AUDIO_SAMPLES 1470U
#define MEDIA_PLAYER_PCM_BYTES (MEDIA_PLAYER_AUDIO_SAMPLES * 2U * sizeof(int16_t))
#define MEDIA_PLAYER_MAX_BLOCK_BYTES (MEDIA_PLAYER_COLOR_BYTES + MEDIA_PLAYER_PCM_BYTES)
#define MEDIA_PLAYER_SDRAM_BASE 0xC0000000UL
#define MEDIA_PLAYER_DMA_BASE 0x20040000UL
#define MEDIA_PLAYER_DMA_DATA __attribute__((section(".media_player_dma"), aligned(32)))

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
} MediaPlayerStats;

extern volatile MediaPlayerStats media_player_stats;

void MediaPlayer_Init(void);
void MediaPlayer_Poll(void);

#endif
