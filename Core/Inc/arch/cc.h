#ifndef MEDIA_PLAYER_LWIP_CC_H
#define MEDIA_PLAYER_LWIP_CC_H

#include "main.h"

#define PACK_STRUCT_STRUCT __attribute__((packed))
#define LWIP_PLATFORM_ASSERT(message) do { (void)(message); Error_Handler(); } while (0)

#endif
