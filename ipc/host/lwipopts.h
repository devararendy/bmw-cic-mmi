/* lwIP for the host bench: one RNDIS interface, IPv4 + DHCP client, raw TCP
 * API in one thread (NO_SYS). The receive window is sized like the CarPlay
 * stack's: a few Mbit/s of H.264 over a USB link with sub-millisecond RTT. */
#ifndef IPC_HOST_LWIPOPTS_H
#define IPC_HOST_LWIPOPTS_H

#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_TIMERS 1
#define LWIP_NETCONN 0
#define LWIP_SOCKET 0

#define MEM_ALIGNMENT 4
#define MEM_SIZE (128 * 1024)
#define MEMP_NUM_PBUF 32
#define MEMP_NUM_TCP_PCB 4
#define MEMP_NUM_TCP_SEG 128
#define PBUF_POOL_SIZE 128
#define PBUF_POOL_BUFSIZE LWIP_MEM_ALIGN_SIZE(1536 + PBUF_LINK_HLEN)
#define PBUF_LINK_HLEN 14
#define ETH_PAD_SIZE 0

#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define LWIP_ARP 1
#define LWIP_ETHERNET 1
#define LWIP_ICMP 1
#define LWIP_DHCP 1
#define LWIP_DHCP_DOES_ACD_CHECK 0
#define LWIP_ACD 0
#define LWIP_AUTOIP 0
#define LWIP_IGMP 0
#define LWIP_DNS 0
#define LWIP_RAW 0
#define LWIP_UDP 1
#define LWIP_TCP 1
#define IP_REASSEMBLY 1
#define IP_FRAG 1

#define TCP_MSS 1460
#define TCP_WND (44 * TCP_MSS)
#define TCP_SND_BUF (8 * TCP_MSS)
#define TCP_SND_QUEUELEN ((4 * (TCP_SND_BUF) + (TCP_MSS - 1)) / (TCP_MSS))
#define TCP_QUEUE_OOSEQ 1
#define TCP_WND_UPDATE_THRESHOLD (TCP_WND / 4)
#define LWIP_TCP_KEEPALIVE 1
#define LWIP_CALLBACK_API 1

/* Android's RNDIS tethering sends TCP segments with data without finishing
 * their checksum (checksum offload left to a NIC that is not there); header-
 * only segments are fine. USB bulk packets carry their own CRC16, so on the
 * USB interface the check is turned off per netif (NETIF_SET_CHECKSUM_CTRL),
 * and an interface over Wi-Fi keeps it. */
#define LWIP_CHECKSUM_CTRL_PER_NETIF 1

#define LWIP_NETIF_STATUS_CALLBACK 1
#define LWIP_NETIF_LINK_CALLBACK 0
#define LWIP_SINGLE_NETIF 1
#define LWIP_HAVE_LOOPIF 0
#define LWIP_NETIF_LOOPBACK 0
#define LWIP_STATS 0
#define LWIP_DEBUG 0

#endif
