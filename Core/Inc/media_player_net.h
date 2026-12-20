#ifndef MEDIA_PLAYER_NET_H
#define MEDIA_PLAYER_NET_H

#include "lwip/netif.h"

err_t MediaPlayer_EthernetInit(struct netif *netif);
void MediaPlayer_EthernetPoll(void);
void MediaPlayer_LinkLost(void);

#endif
