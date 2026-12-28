#pragma once
// lwIP without an OS: every lwIP call is made from WifiTask.
#define NO_SYS                  1
#define SYS_LIGHTWEIGHT_PROT    0
#define LWIP_NETCONN            0
#define LWIP_SOCKET             0
#define LWIP_STATS              0

#define MEM_ALIGNMENT           4
#define MEM_SIZE                (8 * 1024)
#define PBUF_POOL_SIZE          6
#define PBUF_POOL_BUFSIZE       1536

#define LWIP_ARP                1
#define LWIP_ETHERNET           1
#define LWIP_IPV4               1
#define LWIP_DHCP               1
#define LWIP_UDP                1
#define LWIP_TCP                1
#define TCP_MSS                 1460
#define TCP_WND                 (2 * TCP_MSS)
#define TCP_SND_BUF             (2 * TCP_MSS)
