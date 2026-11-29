#ifndef _BRK_NET_H
#define _BRK_NET_H

#include <net/if.h>
#include <stdint.h>

/* BRK's per-interface statistics ioctl (not part of the Linux ABI). */
#define SIOCGIFSTATS 0x89f0

struct ifstats {
	char ifs_name[IFNAMSIZ];
	uint64_t rx_packets;
	uint64_t tx_packets;
	uint64_t rx_bytes;
	uint64_t tx_bytes;
	uint64_t rx_errors;
	uint64_t tx_errors;
	uint64_t rx_dropped;
	uint64_t tx_dropped;
};

#endif
