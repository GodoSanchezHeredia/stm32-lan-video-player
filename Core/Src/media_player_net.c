#include "media_player.h"
#include "media_player_net.h"
#include "eth.h"
#include "lan8742.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"
#include <stddef.h>
#include <string.h>

#define ETH_BUFFER_BYTES 1536U
#define ETH_RX_POLL_BUDGET 8U

typedef struct RxBuffer RxBuffer;
struct RxBuffer {
    uint8_t data[ETH_BUFFER_BYTES];
    RxBuffer *next;
    uint16_t length;
    uint8_t busy;
};

static RxBuffer rx_buffers[ETH_RX_DESC_CNT + 2U] MEDIA_PLAYER_DMA_DATA;
static uint8_t tx_buffer[ETH_BUFFER_BYTES] MEDIA_PLAYER_DMA_DATA;
static lan8742_Object_t phy;
static struct netif *interface;
static uint32_t last_link_check;

static int32_t phy_init(void)
{
    HAL_ETH_SetMDIOClockRange(&heth);
    return 0;
}

static int32_t phy_deinit(void)
{
    return 0;
}

static int32_t phy_read(uint32_t addr, uint32_t reg, uint32_t *value)
{
    return HAL_ETH_ReadPHYRegister(&heth, addr, reg, value) == HAL_OK ? 0 : -1;
}

static int32_t phy_write(uint32_t addr, uint32_t reg, uint32_t value)
{
    return HAL_ETH_WritePHYRegister(&heth, addr, reg, value) == HAL_OK ? 0 : -1;
}

static int32_t phy_tick(void)
{
    return (int32_t)HAL_GetTick();
}

static err_t transmit(struct netif *netif, struct pbuf *packet)
{
    (void)netif;
    if (packet->tot_len > sizeof(tx_buffer) ||
        pbuf_copy_partial(packet, tx_buffer, packet->tot_len, 0) != packet->tot_len) {
        return ERR_BUF;
    }

    ETH_BufferTypeDef buffer = {
        .buffer = tx_buffer,
        .len = packet->tot_len,
        .next = NULL,
    };
    ETH_TxPacketConfigTypeDef config = {
        .Attributes = ETH_TX_PACKETS_FEATURES_CRCPAD | ETH_TX_PACKETS_FEATURES_CSUM,
        .ChecksumCtrl = ETH_CHECKSUM_DISABLE,
        .CRCPadCtrl = ETH_CRC_PAD_INSERT,
        .Length = packet->tot_len,
        .TxBuffer = &buffer,
    };
    /* LwIP generates and checks the IP/TCP checksums in software. */
    return HAL_ETH_Transmit(&heth, &config, 2) == HAL_OK ? ERR_OK : ERR_IF;
}

void HAL_ETH_RxAllocateCallback(uint8_t **data)
{
    *data = NULL;
    for (unsigned i = 0; i < sizeof(rx_buffers) / sizeof(rx_buffers[0]); ++i) {
        if (!rx_buffers[i].busy) {
            rx_buffers[i].busy = 1;
            *data = rx_buffers[i].data;
            return;
        }
    }
}

void HAL_ETH_RxLinkCallback(void **start, void **end, uint8_t *data, uint16_t length)
{
    RxBuffer *buffer = (RxBuffer *)(data - offsetof(RxBuffer, data));
    buffer->length = length;
    buffer->next = NULL;
    /* HAL clears the start after delivering a frame, leaving the old end. */
    if (*start == NULL) {
        *start = buffer;
    } else {
        ((RxBuffer *)*end)->next = buffer;
    }
    *end = buffer;
}

static struct pbuf *copy_received(RxBuffer *chain)
{
    unsigned length = 0;
    for (RxBuffer *buffer = chain; buffer != NULL; buffer = buffer->next) {
        length += buffer->length;
    }

    struct pbuf *packet = NULL;
    if (length >= 14 && length <= ETH_BUFFER_BYTES) {
        packet = pbuf_alloc(PBUF_RAW, (u16_t)length, PBUF_POOL);
    }
    u16_t offset = 0;
    for (RxBuffer *buffer = chain; buffer != NULL; buffer = buffer->next) {
        if (packet != NULL &&
            pbuf_take_at(packet, buffer->data, buffer->length, offset) != ERR_OK) {
            pbuf_free(packet);
            packet = NULL;
        }
        offset += buffer->length;
        buffer->busy = 0;
    }
    return packet;
}

static void update_link(void)
{
    int32_t state = LAN8742_GetLinkState(&phy);
    switch (state) {
    case LAN8742_STATUS_100MBITS_FULLDUPLEX:
    case LAN8742_STATUS_100MBITS_HALFDUPLEX:
    case LAN8742_STATUS_10MBITS_FULLDUPLEX:
    case LAN8742_STATUS_10MBITS_HALFDUPLEX:
        if (!netif_is_link_up(interface)) {
            ETH_MACConfigTypeDef config;
            HAL_ETH_GetMACConfig(&heth, &config);
            config.Speed = (state == LAN8742_STATUS_100MBITS_FULLDUPLEX ||
                            state == LAN8742_STATUS_100MBITS_HALFDUPLEX)
                           ? ETH_SPEED_100M : ETH_SPEED_10M;
            config.DuplexMode = (state == LAN8742_STATUS_100MBITS_FULLDUPLEX ||
                                 state == LAN8742_STATUS_10MBITS_FULLDUPLEX)
                                ? ETH_FULLDUPLEX_MODE : ETH_HALFDUPLEX_MODE;
            if (HAL_ETH_SetMACConfig(&heth, &config) == HAL_OK &&
                HAL_ETH_Start(&heth) == HAL_OK) {
                media_player_stats.link_up = 1;
                netif_set_link_up(interface);
            }
        }
        break;
    default:
        if (netif_is_link_up(interface)) {
            netif_set_link_down(interface);
            HAL_ETH_Stop(&heth);
            media_player_stats.link_up = 0;
            MediaPlayer_LinkLost();
        }
        break;
    }
}

err_t MediaPlayer_EthernetInit(struct netif *netif)
{
    memset(rx_buffers, 0, sizeof(rx_buffers));
    lan8742_IOCtx_t io = {phy_init, phy_deinit, phy_write, phy_read, phy_tick};
    if (LAN8742_RegisterBusIO(&phy, &io) != LAN8742_STATUS_OK ||
        LAN8742_Init(&phy) != LAN8742_STATUS_OK) {
        return ERR_IF;
    }

    interface = netif;
    netif->name[0] = 'e';
    netif->name[1] = 'n';
    netif->hwaddr_len = ETH_HWADDR_LEN;
    for (unsigned i = 0; i < ETH_HWADDR_LEN; ++i) {
        netif->hwaddr[i] = heth.Init.MACAddr[i];
    }
    netif->mtu = 1500;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP;
    netif->output = etharp_output;
    netif->linkoutput = transmit;
    last_link_check = HAL_GetTick() - 100U;
    return ERR_OK;
}

void MediaPlayer_EthernetPoll(void)
{
    uint32_t now = HAL_GetTick();
    if (now - last_link_check >= 100U) {
        last_link_check = now;
        update_link();
    }

    if (!netif_is_link_up(interface)) {
        return;
    }
    /* Bound the time spent handling a burst before returning to playback. */
    for (unsigned i = 0; i < ETH_RX_POLL_BUDGET; ++i) {
        void *chain = NULL;
        if (HAL_ETH_ReadData(&heth, &chain) != HAL_OK || chain == NULL) {
            break;
        }
        struct pbuf *packet = copy_received(chain);
        if (packet != NULL && interface->input(packet, interface) != ERR_OK) {
            pbuf_free(packet);
        }
    }
}
