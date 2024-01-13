#include <linux/bpf.h>
#include <bpf/bpf_helpers.h>

struct {
	__uint(type, BPF_MAP_TYPE_ARRAY);
	__type(key, __u32);
	__type(value, long);
	__uint(max_entries, 256);
} xdp_stats_map SEC(".maps");

#ifndef __section
# define __section(NAME)                  \
	__attribute__((section(NAME), used))
#endif

__section("xdp_prog")
int xdp_drop(struct xdp_md *ctx)
{
	long *value;
	__u32 key = XDP_DROP; /* XDP_DROP = 1 */
	value = bpf_map_lookup_elem(&xdp_stats_map, &key);
	if (value)
		__sync_fetch_and_add(value, 1);

	return XDP_DROP;
}

char __license[] __section("license") = "GPL";
