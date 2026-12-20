#ifndef LWIPOPTS_H
#define LWIPOPTS_H

#define NO_SYS                          1
#define SYS_LIGHTWEIGHT_PROT            0
#define LWIP_NETCONN                    0
#define LWIP_SOCKET                     0
#define LWIP_IPV4                       1
#define LWIP_IPV6                       0
#define LWIP_DHCP                       0
#define LWIP_UDP                        0
#define LWIP_TCP                        1
#define LWIP_ARP                        1
#define LWIP_ICMP                       1
#define LWIP_NETIF_LINK_CALLBACK        1
#define IP_REASSEMBLY                   0
#define IP_FRAG                         0

#define MEM_ALIGNMENT                   4
#define MEM_SIZE                        (12 * 1024)
#define TCP_MSS                         1460
#define TCP_WND                         (24 * TCP_MSS)
#define TCP_SND_BUF                     (2 * TCP_MSS)
#define TCP_WND_UPDATE_THRESHOLD        (2 * TCP_MSS)
#define TCP_OOSEQ_MAX_PBUFS             8
#define MEMP_NUM_TCP_PCB                4
#define MEMP_NUM_TCP_PCB_LISTEN         2
#define PBUF_POOL_SIZE                  56

#endif
