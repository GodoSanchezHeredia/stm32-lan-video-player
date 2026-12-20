#ifndef NETWORK_CONFIG_H
#define NETWORK_CONFIG_H

#include <stdbool.h>

struct netif;

void NetworkConfig_Init(struct netif *netif);
void NetworkConfig_Poll(bool player_idle);

#endif
