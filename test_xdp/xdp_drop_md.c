#include <linux/bpf.h>
#include <bpf/bpf_helpers.h>

#ifndef __section
# define __section(NAME)                  \
		__attribute__((section(NAME), used))
#endif

__section("xdp_prog")
int xdp_drop(struct xdp_md *ctx)
{
		//bpf_xdp_adjust_meta(ctx,4);
		void* data = (void*)(long)(ctx->data);
		void* md = (void*)(long)(ctx->data_meta);
		if (md+3<data) {
			bpf_printk("meta: %x\n", *(__u32*)md); 
			//bpf_printk("meta: %x\n", *(__u32*)data); 
		}	
		//bpf_printk("meta: %c %c %c %c \n", (__u8)(ctx->data_meta),((__u8)ctx->data_meta+1),((__u8)ctx->data_meta+2),((__u8)ctx->data_meta+3)); 
		return XDP_DROP;
}

char __license[] __section("license") = "GPL";
