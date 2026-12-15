/*
 * lwipopts.h — lwIP 2.1.2 configuration for the RT-Spark baby monitor.
 * NO_SYS = 1: lwIP is owned by exactly one FreeRTOS task (NetTask). Other tasks talk to
 * NetTask through FreeRTOS queues, so no lwIP core locking / sys_arch port is required.
 * All lwIP memory (heap + pbuf pool) is static .bss in DMA-capable SRAM.
 */
#ifndef LWIPOPTS_H
#define LWIPOPTS_H

#define NO_SYS                          1
#define LWIP_TIMERS                     1
#define SYS_LIGHTWEIGHT_PROT            0
#define LWIP_NETCONN                    0
#define LWIP_SOCKET                     0

/* ---- Memory ---- */
#define MEM_ALIGNMENT                   4
#define MEM_SIZE                        (16 * 1024)
#define MEMP_NUM_PBUF                   16
#define MEMP_NUM_UDP_PCB                4
#define MEMP_NUM_TCP_PCB                4
#define MEMP_NUM_TCP_PCB_LISTEN         1
#define MEMP_NUM_TCP_SEG                16
#define MEMP_NUM_SYS_TIMEOUT            (LWIP_NUM_SYS_TIMEOUT_INTERNAL + 6)
#define PBUF_POOL_SIZE                  10
#define PBUF_POOL_BUFSIZE               1536

/* ---- Protocols ---- */
#define LWIP_IPV4                       1
#define LWIP_IPV6                       0
#define LWIP_ARP                        1
#define LWIP_ETHERNET                   1
#define LWIP_ICMP                       1
#define LWIP_RAW                        0
#define LWIP_UDP                        1
#define LWIP_TCP                        1
#define LWIP_DHCP                       1
#define DHCP_DOES_ARP_CHECK             0
#define LWIP_AUTOIP                     0
#define LWIP_IGMP                       0
#define LWIP_DNS                        0
#define LWIP_SNTP                       1

/* ---- TCP ---- */
#define TCP_MSS                         1460
#define TCP_WND                         (4 * TCP_MSS)
#define TCP_SND_BUF                     (4 * TCP_MSS)
#define TCP_SND_QUEUELEN                ((4 * TCP_SND_BUF) / TCP_MSS)
#define LWIP_TCP_KEEPALIVE              1

/* ---- Netif ---- */
#define LWIP_NETIF_STATUS_CALLBACK      1
#define LWIP_NETIF_LINK_CALLBACK        1
#define LWIP_NETIF_HOSTNAME             1
#define LWIP_SINGLE_NETIF               1

/* ---- MQTT client (apps/mqtt) ---- */
#define MQTT_OUTPUT_RINGBUF_SIZE        4096
#define MQTT_VAR_HEADER_BUFFER_LEN      256
#define MQTT_REQ_MAX_IN_FLIGHT          8
#define MQTT_CONNECT_TIMOUT             20   /* (sic) lwIP spelling */

/* ---- SNTP: sets the device wall clock (see net_task.c) ---- */
#define SNTP_SERVER_DNS                 0
#define SNTP_UPDATE_DELAY               (15 * 60 * 1000)
void net_sntp_set_time(unsigned long sec, unsigned long us);
#define SNTP_SET_SYSTEM_TIME_US(sec, us) net_sntp_set_time((unsigned long)(sec), (unsigned long)(us))

/* ---- Misc ---- */
#define LWIP_STATS                      0
#define LWIP_ERRNO_STDINCLUDE           1
#define LWIP_PROVIDE_ERRNO              0
#define LWIP_DEBUG                      0
#define LWIP_CHKSUM_ALGORITHM           3

#endif /* LWIPOPTS_H */
