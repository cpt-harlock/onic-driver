#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <bpf/bpf_helpers.h>

#ifndef __section
# define __section(NAME)                  \
		__attribute__((section(NAME), used))
#endif

#define DEBUG 0

typedef struct s_meta {
	//unsigned short len;
	unsigned short offset;
}	t_meta;

__attribute__((__always_inline__))
static inline int packet_process(struct ethhdr *ethhdr, unsigned int len) {
	return 0;
}

__section("xdp_prog")
int xdp_pass(struct xdp_md *ctx)
{
	void	*data_end = (void*)(long)ctx->data_end;
	void	*data = (void*)(long)ctx->data;
	void	*md = (void*)(long)ctx->data_meta;

	if (md + 2 > data) {
		#if DEBUG
			bpf_printk("metadata %p %p", md, data);
			bpf_printk("metadata too big\n");
		#endif
		return XDP_DROP + (XDP_DROP << 4);
	}
	t_meta	*meta = md;
	#if DEBUG
		bpf_printk("metadata: %x", meta->offset);
	#endif

	struct ethhdr *eth1 = data;
	if (data + sizeof(*eth1) > data_end
		|| data + meta->offset > data_end) {
		#if DEBUG
			bpf_printk("eth1 header too big\n");
		#endif
		return XDP_DROP + (XDP_DROP << 4);
	}
        /*
	if (data + meta->offset > data_end) {
		#if DEBUG
			bpf_printk("eth2 offset too big\n");
		#endif
		return XDP_PASS + (XDP_DROP << 4);
	}*/

	struct ethhdr *eth2 = md + meta->offset;
	if (md + meta->offset + sizeof(*eth2) > data_end) {
		#if DEBUG
			bpf_printk("eth2 header too big\n");
		#endif
		return XDP_PASS + (XDP_DROP << 4);
	}
	//bpf_printk("yay");

	int r1 = packet_process(eth1,meta->offset);
	int r2 = packet_process(eth2,data_end-(void*)eth2);
	return r1 + (r2 <<4); 
	//return XDP_PASS + (XDP_PASS << 4);
}

char __license[] __section("license") = "GPL";

