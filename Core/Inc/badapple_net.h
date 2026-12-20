#ifndef BADAPPLE_NET_H
#define BADAPPLE_NET_H

#include "lwip/netif.h"

err_t BadApple_EthernetInit(struct netif *netif);
void BadApple_EthernetPoll(void);
void BadApple_LinkLost(void);

#endif
