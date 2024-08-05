#include <linux/bpf.h>
#include <bpf/bpf_helpers.h>

struct {
	__uint(type, BPF_MAP_TYPE_ARRAY);
	__uint(max_entries, 1);
	__type(key, __u32);
	__type(value, __u32);
} my_map SEC("maps");

#ifndef __section
# define __section(NAME)                  \
	__attribute__((section(NAME), used))
#endif

SEC("xdp")
int xdp_drop(struct xdp_md *ctx)
{
	__u32 key = XDP_DROP; /* XDP_DROP = 1 */
	__u32* value = bpf_map_lookup_elem(&my_map, &key);
	if (value)
		__sync_fetch_and_add(value, 1);

	return XDP_DROP;
}

char __license[] __section("license") = "GPL";
