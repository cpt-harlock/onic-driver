#include <linux/bpf.h>
#include <linux/types.h>
#include <linux/in.h>
#include <linux/if_ether.h>
#include <bpf/bpf_helpers.h>

#ifndef __section
# define __section(NAME)                  \
		__attribute__((section(NAME), used))
#endif


__section("xdp_prog")
int xdp_drop(struct xdp_md *ctx)
{
	void* data         = (void*)(long)ctx->data;
	void* data_end = (void*)(long)ctx->data_end;
	
	struct ethhdr *ethernet;
	__u64 nh_off = 0;
	__u64 temp = 0;

	/*ethernet = data;
	nh_off = sizeof(*ethernet);
	if (data  + nh_off  > data_end)
		return XDP_DROP;

	memcpy(&temp, ethernet->h_source,6);
	memcpy(ethernet->h_source,ethernet->h_dest,6);
	memcpy(ethernet->h_dest,&temp,6);
	*/

	return XDP_DROP;
}

char __license[] __section("license") = "GPL";
