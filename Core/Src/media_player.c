#include "media_player.h"
#include "media_player_net.h"
#include "fmc.h"
#include "i2c.h"
#include "ltdc.h"
#include "sai.h"
#include "wm8994.h"
#include "lwip/init.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include <stdbool.h>
#include <string.h>

#define MONO_TCP_PORT 5000U
#define COLOR_TCP_PORT 5001U
#define RING_BLOCKS 48U
#define MONO_PREBUFFER_BLOCKS 12U
#define COLOR_PREBUFFER_BLOCKS 36U
#define PCM_HALFWORDS (MEDIA_PLAYER_AUDIO_SAMPLES * 2U)
#define CODEC_ADDRESS 0x34U
#define VIDEO_SLICE_PIXELS (16U * MEDIA_PLAYER_WIDTH)

typedef struct {
    uint32_t framebuffer[2][MEDIA_PLAYER_PIXELS / 2U];
    uint8_t blocks[RING_BLOCKS][MEDIA_PLAYER_MAX_BLOCK_BYTES];
    uint8_t staged_video[MEDIA_PLAYER_COLOR_BYTES];
} PlayerMemory;

static PlayerMemory *const memory = (PlayerMemory *)MEDIA_PLAYER_SDRAM_BASE;
_Static_assert(sizeof(PlayerMemory) <= 8U * 1024U * 1024U, "SDRAM capacity");
_Static_assert(sizeof(memory->framebuffer[0]) % 32U == 0, "LCD cache-line boundary");
_Static_assert(MEDIA_PLAYER_MONO_BYTES + MEDIA_PLAYER_PCM_BYTES == 22200U, "Monochrome wire block size");
_Static_assert(MEDIA_PLAYER_MAX_BLOCK_BYTES == 136440U, "Color wire block size");

volatile MediaPlayerStats media_player_stats;

static struct netif network;
static struct tcp_pcb *client;
static struct pbuf *pending;
static bool session;
static bool input_ended;
static bool playing;
static bool rebuffering;
static unsigned head, queued, partial, video_bytes;

static uint16_t pcm[2][PCM_HALFWORDS] MEDIA_PLAYER_DMA_DATA;
static DMA_HandleTypeDef audio_dma;
static volatile uint32_t dma_epoch;
static volatile bool dma_failed;
static uint32_t serviced_epoch;
static bool audio_valid[2];

static uint16_t color_table[256];
static bool video_pending, video_ready;
static unsigned front, video_offset;
static volatile bool reload_pending;

static void init_sdram(void)
{
    /* IS42S16400J power-up sequence from the Discovery BSP, CAS 3. */
    FMC_SDRAM_CommandTypeDef command = {
        .CommandMode = FMC_SDRAM_CMD_CLK_ENABLE,
        .CommandTarget = FMC_SDRAM_CMD_TARGET_BANK1,
        .AutoRefreshNumber = 1,
    };
    if (HAL_SDRAM_SendCommand(&hsdram1, &command, 100) != HAL_OK) {
        Error_Handler();
    }
    HAL_Delay(1);
    command.CommandMode = FMC_SDRAM_CMD_PALL;
    if (HAL_SDRAM_SendCommand(&hsdram1, &command, 100) != HAL_OK) {
        Error_Handler();
    }
    command.CommandMode = FMC_SDRAM_CMD_AUTOREFRESH_MODE;
    command.AutoRefreshNumber = 8;
    if (HAL_SDRAM_SendCommand(&hsdram1, &command, 100) != HAL_OK) {
        Error_Handler();
    }
    command.CommandMode = FMC_SDRAM_CMD_LOAD_MODE;
    command.AutoRefreshNumber = 1;
    command.ModeRegisterDefinition = 0x0230U; /* BL=1, sequential, CAS 3, single write. */
    uint32_t refresh = (HAL_RCC_GetHCLKFreq() / 2U / 1000U) * 64U / 4096U - 20U;
    if (HAL_SDRAM_SendCommand(&hsdram1, &command, 100) != HAL_OK ||
        HAL_SDRAM_ProgramRefreshRate(&hsdram1, refresh) != HAL_OK) {
        Error_Handler();
    }
}

void AUDIO_IO_Init(void)
{
    /* I2C3 is already initialized by CubeMX. */
}

void AUDIO_IO_DeInit(void)
{
}

void AUDIO_IO_Delay(uint32_t delay)
{
    HAL_Delay(delay);
}

void AUDIO_IO_Write(uint8_t addr, uint16_t reg, uint16_t value)
{
    uint8_t bytes[] = {(uint8_t)(value >> 8), (uint8_t)value};
    if (HAL_I2C_Mem_Write(&hi2c3, addr, reg, I2C_MEMADD_SIZE_16BIT,
                          bytes, sizeof(bytes), 100) != HAL_OK) {
        Error_Handler();
    }
}

uint16_t AUDIO_IO_Read(uint8_t addr, uint16_t reg)
{
    uint8_t bytes[2] = {0};
    if (HAL_I2C_Mem_Read(&hi2c3, addr, reg, I2C_MEMADD_SIZE_16BIT,
                         bytes, sizeof(bytes), 100) != HAL_OK) {
        Error_Handler();
    }
    return (uint16_t)((bytes[0] << 8) | bytes[1]);
}

static void start_dma(void)
{
    memset(pcm, 0, sizeof(pcm));
    __HAL_SAI_CLEAR_FLAG(&hsai_BlockA2, SAI_FLAG_OVRUDR | SAI_FLAG_WCKCFG |
                         SAI_FLAG_CNRDY | SAI_FLAG_AFSDET | SAI_FLAG_LFSDET);
    __DSB();
    if (HAL_SAI_Transmit_DMA(&hsai_BlockA2, (uint8_t *)pcm, 2U * PCM_HALFWORDS) != HAL_OK) {
        Error_Handler();
    }
}

static void init_audio(void)
{
    __HAL_RCC_DMA2_CLK_ENABLE();
    audio_dma.Instance = DMA2_Stream4;
    audio_dma.Init.Channel = DMA_CHANNEL_3;
    audio_dma.Init.Direction = DMA_MEMORY_TO_PERIPH;
    audio_dma.Init.PeriphInc = DMA_PINC_DISABLE;
    audio_dma.Init.MemInc = DMA_MINC_ENABLE;
    audio_dma.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    audio_dma.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    audio_dma.Init.Mode = DMA_CIRCULAR;
    audio_dma.Init.Priority = DMA_PRIORITY_HIGH;
    audio_dma.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&audio_dma) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(&hsai_BlockA2, hdmatx, audio_dma);
    HAL_NVIC_SetPriority(DMA2_Stream4_IRQn, 4, 0);
    HAL_NVIC_EnableIRQ(DMA2_Stream4_IRQn);
    HAL_NVIC_SetPriority(SAI2_IRQn, 4, 0);
    HAL_NVIC_EnableIRQ(SAI2_IRQn);

    start_dma(); /* Silence provides stable MCLK during codec initialization. */
    if (wm8994_drv.ReadID(CODEC_ADDRESS) != WM8994_ID) {
        Error_Handler();
    }
    wm8994_drv.Reset(CODEC_ADDRESS);
    if (wm8994_drv.Init(CODEC_ADDRESS, OUTPUT_DEVICE_HEADPHONE, 65, AUDIO_FREQUENCY_44K) != 0 ||
        wm8994_drv.Play(CODEC_ADDRESS, &pcm[0][0], sizeof(pcm)) != 0) {
        Error_Handler();
    }
    serviced_epoch = dma_epoch;
}

void DMA2_Stream4_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&audio_dma);
}

void SAI2_IRQHandler(void)
{
    HAL_SAI_IRQHandler(&hsai_BlockA2);
}

void HAL_SAI_TxHalfCpltCallback(SAI_HandleTypeDef *sai)
{
    if (sai == &hsai_BlockA2) {
        ++dma_epoch;
    }
}

void HAL_SAI_TxCpltCallback(SAI_HandleTypeDef *sai)
{
    if (sai == &hsai_BlockA2) {
        ++dma_epoch;
    }
}

void HAL_SAI_ErrorCallback(SAI_HandleTypeDef *sai)
{
    if (sai == &hsai_BlockA2) {
        ++media_player_stats.audio_dma_errors;
        dma_failed = true;
    }
}

void HAL_LTDC_ReloadEventCallback(LTDC_HandleTypeDef *ltdc)
{
    if (ltdc == &hltdc && reload_pending) {
        ++media_player_stats.displayed_frames;
        reload_pending = false;
    }
}

static void disconnected(void *arg, err_t error)
{
    (void)arg;
    (void)error;
    client = NULL;
    input_ended = true;
}

void MediaPlayer_LinkLost(void)
{
    if (client != NULL) {
        tcp_abort(client); /* disconnected() detaches the PCB. */
    }
}

static err_t receive(void *arg, struct tcp_pcb *pcb, struct pbuf *data, err_t error)
{
    (void)arg;
    (void)pcb;
    if (error != ERR_OK) {
        if (data != NULL) {
            pbuf_free(data);
        }
        return ERR_OK;
    }
    if (data == NULL) {
        input_ended = true;
    } else if (pending == NULL) {
        pending = data;
    } else {
        pbuf_cat(pending, data);
    }
    return ERR_OK;
}

static err_t accept_client(void *arg, struct tcp_pcb *pcb, err_t error)
{
    (void)arg;
    if (error != ERR_OK || pcb == NULL) {
        return error;
    }
    if (session) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    client = pcb;
    video_bytes = pcb->local_port == COLOR_TCP_PORT ? MEDIA_PLAYER_COLOR_BYTES : MEDIA_PLAYER_MONO_BYTES;
    input_ended = false;
    session = true;
    ++media_player_stats.sessions;
    tcp_recv(pcb, receive);
    tcp_err(pcb, disconnected);
    return ERR_OK;
}

static void listen_on(uint16_t port)
{
    struct tcp_pcb *server = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (server == NULL || tcp_bind(server, IP_ADDR_ANY, port) != ERR_OK) {
        Error_Handler();
    }
    server = tcp_listen(server);
    if (server == NULL) {
        Error_Handler();
    }
    tcp_accept(server, accept_client);
}

static void init_network(void)
{
    ip4_addr_t address, mask, gateway;
    IP4_ADDR(&address, 192, 168, 4, 20);
    IP4_ADDR(&mask, 255, 255, 255, 0);
    IP4_ADDR(&gateway, 0, 0, 0, 0);
    lwip_init();
    if (netif_add(&network, &address, &mask, &gateway, NULL,
                  MediaPlayer_EthernetInit, ethernet_input) == NULL) {
        Error_Handler();
    }
    netif_set_default(&network);
    netif_set_up(&network);
    listen_on(MONO_TCP_PORT);
    listen_on(COLOR_TCP_PORT);
}

u32_t sys_now(void)
{
    return HAL_GetTick();
}

static void assemble_blocks(void)
{
    /* Give TCP credit only after copying into the ring. The pending chain is
       bounded by TCP_WND, even when the sender outpaces playback. */
    const unsigned block_bytes = video_bytes + MEDIA_PLAYER_PCM_BYTES;
    u16_t copied = 0;
    while (pending != NULL && queued < RING_BLOCKS) {
        unsigned tail = (head + queued) % RING_BLOCKS;
        unsigned remaining = block_bytes - partial;
        u16_t amount = pending->len;
        if (amount > remaining) {
            amount = (u16_t)remaining;
        }
        if (amount == 0) {
            struct pbuf *empty = pending;
            pending = empty->next;
            empty->next = NULL;
            pbuf_free(empty);
            continue;
        }
        memcpy(memory->blocks[tail] + partial, pending->payload, amount);
        pending = pbuf_free_header(pending, amount);
        copied += amount;
        partial += amount;
        if (partial == block_bytes) {
            partial = 0;
            media_player_stats.queued_blocks = ++queued;
            ++media_player_stats.received_blocks;
        }
    }
    if (client != NULL && copied != 0) {
        tcp_recved(client, copied);
    }
    if (input_ended && pending == NULL) {
        media_player_stats.dropped_partial_bytes += partial;
        partial = 0;
        if (client != NULL) {
            /* The PCB can outlive this playback while TCP completes its close. */
            tcp_err(client, NULL);
            tcp_recv(client, NULL);
            if (tcp_close(client) == ERR_OK) {
                client = NULL;
            } else {
                tcp_err(client, disconnected);
                tcp_recv(client, receive);
            }
        }
    }
}

static void show_video(void)
{
    unsigned back = front ^ 1U;
    if (HAL_LTDC_SetAddress_NoReload(&hltdc, (uint32_t)memory->framebuffer[back], 0) != HAL_OK) {
        Error_Handler();
    }
    reload_pending = true;
    if (HAL_LTDC_Reload(&hltdc, LTDC_RELOAD_VERTICAL_BLANKING) != HAL_OK) {
        Error_Handler();
    }
    front = back;
}

static void service_audio(void)
{
    uint32_t epoch = dma_epoch;
    uint32_t elapsed = epoch - serviced_epoch;
    if (dma_failed || elapsed > 1) {
        if (elapsed > 1) {
            ++media_player_stats.audio_underruns;
        }
        if (HAL_SAI_DMAStop(&hsai_BlockA2) != HAL_OK) {
            Error_Handler();
        }
        dma_failed = false;
        dma_epoch = serviced_epoch = 0;
        audio_valid[0] = audio_valid[1] = false;
        video_ready = video_pending = false;
        start_dma();
        return;
    }
    if (elapsed == 0) {
        return;
    }

    serviced_epoch = epoch;
    media_player_stats.dma_stereo_samples += MEDIA_PLAYER_AUDIO_SAMPLES;
    unsigned current = epoch & 1U;
    unsigned free_half = current ^ 1U;
    if (audio_valid[free_half]) {
        ++media_player_stats.played_blocks;
    }
    if (audio_valid[current]) {
        if (video_ready) {
            show_video();
        } else {
            ++media_player_stats.video_misses;
        }
    }
    video_ready = video_pending = false;

    unsigned prebuffer = video_bytes == MEDIA_PLAYER_COLOR_BYTES
                         ? COLOR_PREBUFFER_BLOCKS : MONO_PREBUFFER_BLOCKS;
    if (!playing && (queued >= prebuffer ||
                     (queued != 0 && input_ended && pending == NULL))) {
        playing = true;
        rebuffering = false;
    }
    audio_valid[free_half] = playing && queued != 0;
    if (audio_valid[free_half]) {
        memcpy(pcm[free_half], memory->blocks[head] + video_bytes, MEDIA_PLAYER_PCM_BYTES);
        memcpy(memory->staged_video, memory->blocks[head], video_bytes);
        head = (head + 1U) % RING_BLOCKS;
        media_player_stats.queued_blocks = --queued;
        video_offset = 0;
        video_pending = true;
    } else {
        memset(pcm[free_half], 0, MEDIA_PLAYER_PCM_BYTES);
        if (playing && !input_ended && video_bytes == MEDIA_PLAYER_COLOR_BYTES) {
            playing = false;
            rebuffering = true;
            ++media_player_stats.audio_rebuffers;
        }
        if ((playing || rebuffering) && !input_ended) {
            ++media_player_stats.audio_underruns;
        }
    }
    __DSB();

    if (session && input_ended && client == NULL && pending == NULL && queued == 0 &&
        !audio_valid[current] && !audio_valid[free_half]) {
        playing = false;
        rebuffering = false;
        session = false;
    }
}

static void __attribute__((optimize("O2"))) prepare_video(void)
{
    static const uint32_t pixels[4] = {0xFFFFFFFFUL, 0x0000FFFFUL, 0xFFFF0000UL, 0};
    uint32_t *back = memory->framebuffer[front ^ 1U];
    unsigned end = video_offset + VIDEO_SLICE_PIXELS;
    if (end > MEDIA_PLAYER_PIXELS) {
        end = MEDIA_PLAYER_PIXELS;
    }
    uint32_t *const start = back + video_offset / 2U;
    uint32_t *dst = start;
    const uint8_t *video = memory->staged_video;
    if (video_bytes == MEDIA_PLAYER_COLOR_BYTES) {
        for (unsigned i = video_offset; i < end; i += 2) {
            *dst++ = color_table[video[i]] | ((uint32_t)color_table[video[i + 1]] << 16);
        }
    } else {
        for (unsigned i = video_offset / 8U; i < end / 8U; ++i) {
            unsigned packed = video[i];
            *dst++ = pixels[packed >> 6];
            *dst++ = pixels[(packed >> 4) & 3U];
            *dst++ = pixels[(packed >> 2) & 3U];
            *dst++ = pixels[packed & 3U];
        }
    }
    SCB_CleanDCache_by_Addr(start, (int32_t)((end - video_offset) * sizeof(uint16_t)));
    video_offset = end;
    video_ready = (video_offset == MEDIA_PLAYER_PIXELS);
    video_pending = !video_ready;
}

void MediaPlayer_Init(void)
{
    init_sdram();
    for (unsigned i = 0; i < 256U; ++i) {
        unsigned red = ((i >> 5) * 31U + 3U) / 7U;
        unsigned green = (((i >> 2) & 7U) * 63U + 3U) / 7U;
        unsigned blue = ((i & 3U) * 31U + 1U) / 3U;
        color_table[i] = (uint16_t)((red << 11) | (green << 5) | blue);
    }
    memset(memory->framebuffer, 0, sizeof(memory->framebuffer));
    SCB_CleanDCache_by_Addr(memory->framebuffer[0], (int32_t)sizeof(memory->framebuffer));
    MX_LTDC_Init();
    init_network();
    init_audio();
}

void MediaPlayer_Poll(void)
{
    service_audio();
    if (video_pending && !reload_pending && dma_epoch == serviced_epoch) {
        prepare_video();
    }
    MediaPlayer_EthernetPoll();
    assemble_blocks();
    sys_check_timeouts();
}
