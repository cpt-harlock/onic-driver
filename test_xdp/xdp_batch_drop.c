#include <linux/bpf.h>
#include <linux/if_ether.h>
//#include <bpf/bpf_helpers.h>

#ifndef __section
# define __section(NAME)                  \
		__attribute__((section(NAME), used))
#endif

#define DEBUG 0

typedef struct s_meta {
	//unsigned short len;
	unsigned short offset;
}	t_meta;


__section("xdp_prog")
int xdp_pass(struct xdp_md *ctx)
{
	return XDP_DROP + (XDP_DROP << 4) + (XDP_DROP << 8) + (XDP_DROP << 12);
}

char __license[] __section("license") = "GPL";

