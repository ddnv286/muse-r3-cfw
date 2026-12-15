/* TCP/IP stack of the WireGuard tunnel (wg.c): a single thread, IPv4, a few TCP connections to Navidrome */
#ifndef LWIPOPTS_H
#define LWIPOPTS_H
#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_NETCONN 0
#define LWIP_SOCKET 0
#define LWIP_STATS 0
#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define LWIP_ARP 0
#define LWIP_ETHERNET 0
#define LWIP_DHCP 0
#define LWIP_DNS 0
#define LWIP_RAW 0
#define LWIP_UDP 1              /* wireguardif needs it; its packets are redirected to a Linux socket */
#define LWIP_TCP 1
#define LWIP_ICMP 1
#define IP_REASSEMBLY 1
#define IP_FRAG 0
#define MEM_LIBC_MALLOC 1
#define MEMP_MEM_MALLOC 1
#define MEM_ALIGNMENT 4
#define MEMP_NUM_TCP_PCB 12
#define MEMP_NUM_SYS_TIMEOUT 12
#define TCP_MSS 1380            /* MTU of the tunnel (1420) minus the headers */
#define LWIP_WND_SCALE 1
#define TCP_RCV_SCALE 2
#define TCP_WND (96 * TCP_MSS)  /* wide window: decent rate despite a distant link */
#define TCP_SND_BUF (8 * TCP_MSS)
#define TCP_QUEUE_OOSEQ 1
#define LWIP_TCP_SACK_OUT 1
#define LWIP_DONT_PROVIDE_BYTEORDER_FUNCTIONS 1
#endif
