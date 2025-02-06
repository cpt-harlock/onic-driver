/*
 * Copyright (c) 2020 Xilinx, Inc.
 * All rights reserved.
 *
 * This source code is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * The full GNU General Public License is included in this distribution in
 * the file called "COPYING".
 */
#include <linux/version.h>
#include <linux/pci.h>
#include <linux/etherdevice.h>
#include <linux/netdevice.h>

#include <linux/bpf.h>
#include <linux/bpf_trace.h>

#include "onic_netdev.h"
#include "qdma_access/qdma_register.h"
#include "onic.h"
#include "qdma_export.h"
#include "onic_custom.h"
#define ONIC_TX_BATCH_SIZE  32
#define ONIC_RX_DESC_STEP 256
#if __has_attribute(__fallthrough__)
#define fallthrough                    __attribute__((__fallthrough__))
#else
#define fallthrough                    do {} while (0)  /* fallthrough */
#endif


volatile uint64_t rx_packets = 0;
volatile uint64_t tx_packets = 0;
volatile uint8_t send_counter_enabled = 0;
volatile uint64_t send_counter_batch = 16;
volatile uint64_t batch_size = 4;
volatile uint64_t old_batch_size = 4;

volatile uint8_t prefetch_enabled = 0;

#if LINUX_VERSION_CODE < KERNEL_VERSION(5,15,0)
#define cant_migrate()

static inline void eth_hw_addr_set(struct net_device *dev, const u8 *addr)
{
	memcpy(dev->dev_addr, addr, ETH_ALEN);
}
#endif

inline static u16 onic_ring_get_real_count(struct onic_ring *ring)
{
	/* Valid writeback entry means one less count of descriptor entries */
	return (ring->wb) ? (ring->count - 1) : ring->count;
}

inline static bool onic_ring_full(struct onic_ring *ring)
{
	u16 real_count = onic_ring_get_real_count(ring);
	return ((ring->next_to_use + 1) % real_count) == ring->next_to_clean;
}

inline static void onic_ring_increment_head(struct onic_ring *ring)
{
	u16 real_count = onic_ring_get_real_count(ring);
	ring->next_to_use = (ring->next_to_use + 1) % real_count;
}

inline static void onic_ring_increment_tail(struct onic_ring *ring)
{
	u16 real_count = onic_ring_get_real_count(ring);
	ring->next_to_clean = (ring->next_to_clean + 1) % real_count;
}

static void onic_tx_clean(struct onic_tx_queue *q)
{
	struct onic_private *priv = netdev_priv(q->netdev);
	struct onic_ring *ring = &q->ring;
	struct qdma_wb_stat wb;
	int work, i;

	if (test_and_set_bit(0, q->state))
		return;
	

	// Unpacking PIDX/CIDX container
	qdma_unpack_wb_stat(&wb, ring->wb);


	if (wb.cidx == ring->next_to_clean) {
		clear_bit(0, q->state);
		return;
	}

	// Descriptors to be cleaned
	// CIDX is the index of the descriptor that the NIC has processed
	// ring->next_to_clean is the index of the descriptor that the driver has processed
	work = wb.cidx - ring->next_to_clean;
	// 'cause it's a ring
	if (work < 0)
		work += onic_ring_get_real_count(ring);

	for (i = 0; i < work; ++i) {
		struct onic_tx_buffer *buf = &q->buffer[ring->next_to_clean];
		struct sk_buff *skb = buf->skb;

		dma_unmap_single(&priv->pdev->dev, buf->dma_addr, buf->len,
				 DMA_TO_DEVICE);
		dev_kfree_skb_any(skb);

		onic_ring_increment_tail(ring);
	}

	clear_bit(0, q->state);
}

static bool onic_rx_high_watermark(struct onic_rx_queue *q)
{
	struct onic_ring *ring = &q->desc_ring;
	int unused;

	unused = ring->next_to_use - ring->next_to_clean;
	if (ring->next_to_use < ring->next_to_clean)
		unused += onic_ring_get_real_count(ring);

	return (unused < (ONIC_RX_DESC_STEP / 2));
}

static void onic_rx_refill(struct onic_rx_queue *q)
{
	struct onic_private *priv = netdev_priv(q->netdev);
	struct onic_ring *ring = &q->desc_ring;

	ring->next_to_use += ONIC_RX_DESC_STEP;
	ring->next_to_use %= onic_ring_get_real_count(ring);

	onic_set_rx_head(priv->hw.qdma, q->qid, ring->next_to_use);
}

#define METADATA_SIZE 8
// NET_SKB_PAD + NET_IP_ALIGN;
//#define IXGBE_XDP_PASS 0
//#define IXGBE_XDP_CONSUMED 1

/*
static struct sk_buff *onic_run_xdp(struct onic_ring  *rx_ring,
				     struct xdp_buff *xdp)
{
	int result = IXGBE_XDP_PASS;
	struct bpf_prog *xdp_prog;
	u32 act;

	rcu_read_lock();
	xdp_prog = READ_ONCE(rx_ring->xdp_prog);

	if (!xdp_prog)
		goto xdp_out;

	act = bpf_prog_run_xdp(xdp_prog, xdp);
	switch (act) {
	case XDP_PASS:
		break;
	default:
//#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,2,0)
		bpf_warn_invalid_xdp_action(NULL,xdp_prog,act);
//#else
		bpf_warn_invalid_xdp_action(act);
//#endif
		fallthrough;
	case XDP_TX:
	//case XDP_ABORTED:
	//	trace_xdp_exception(rx_ring->netdev, xdp_prog, act);
		// fallthrough -- handle aborts by dropping packet //
	case XDP_DROP:
		result = IXGBE_XDP_CONSUMED;
		break;
	}
xdp_out:
	rcu_read_unlock();
	return ERR_PTR(-result);
}
*/

typedef struct s_meta {
	//unsigned short len;
	unsigned short offset;
}	t_meta;

#define pr_info_debug(fmt, ...) \
	//pr_info(fmt, ##__VA_ARGS__)
//

static int onic_rx_poll(struct napi_struct *napi, int budget)
{
	struct onic_rx_queue *q =
		container_of(napi, struct onic_rx_queue, napi);
	struct onic_private *priv = netdev_priv(q->netdev);
	u16 qid = q->qid;
	struct onic_ring *desc_ring = &q->desc_ring;
	struct onic_ring *cmpl_ring = &q->cmpl_ring;
	struct qdma_c2h_cmpl cmpl, cmpl_following;
	struct qdma_c2h_cmpl cmpl_array[4];
	struct qdma_c2h_cmpl_stat cmpl_stat, cmpl_stat_following;
	struct onic_rx_buffer old_buff;
	dma_addr_t rx_dma_addr;
	u8* rx_desc, *rx_desc_following;
	u8* rx_desc_array[4];
	u8 *cmpl_ptr;
	u8 *cmpl_stat_ptr;
	u32 color_stat;
	int work = 0;
	int i,rv;
        unsigned int delta = 0;	
	bool napi_cmpl_rval = 0;
	bool flipped = 0;
	bool debug = 0;
	bool xdp_drop_flag=false;
	metadata_header_t metadata_header;
	int skipped = 0;
	int process_single_packet;

	//pr_info("Queue id: %u", qid);

	for (i = 0; i < priv->num_tx_queues; i++)
		onic_tx_clean(priv->tx_queue[i]);

	// getting ptr to first completion descriptor to clear
	// recall that this is used to signal rx packets
	cmpl_ptr =
		cmpl_ring->desc + QDMA_C2H_CMPL_SIZE * cmpl_ring->next_to_clean;
	cmpl_stat_ptr =
		cmpl_ring->desc + QDMA_C2H_CMPL_SIZE * (cmpl_ring->count - 1);

	//pr_info("Before unpacking completion descriptors\n");
	qdma_unpack_c2h_cmpl(&cmpl, cmpl_ptr);
	//qdma_unpack_c2h_cmpl(&cmpl_following, (((cmpl_ring->next_to_clean + 1) % onic_ring_get_real_count(cmpl_ring)) * QDMA_C2H_CMPL_SIZE) + cmpl_ring->desc);
	qdma_unpack_c2h_cmpl_stat(&cmpl_stat, cmpl_stat_ptr);
	//pr_info("After unpacking completion descriptors\n");

	color_stat = cmpl_stat.color;
	if (debug)
		netdev_info(
			q->netdev,
			"\n (qid %d) rx_poll:  cmpl_stat_pidx %u, color_cmpl_stat %u, cmpl_ring next_to_clean %u, cmpl_stat_cidx %u, intr_state %u, cmpl_ring->count %u (rx_packets %lld)",
			qid,cmpl_stat.pidx, color_stat, cmpl_ring->next_to_clean,
			cmpl_stat.cidx, cmpl_stat.intr_state, cmpl_ring->count,priv->netdev_stats.rx_packets);

	if (debug)
		netdev_info(
			q->netdev,
			"c2h_cmpl pkt_id %u, pkt_len %u, error %u, color %u cmpl_ring->color:%u",
			cmpl.pkt_id, cmpl.pkt_len, cmpl.err, cmpl.color,
			cmpl_ring->color);

	//pr_info_debug(
	//	"\n (qid %d) rx_poll:  cmpl_stat_pidx %u, color_cmpl_stat %u, cmpl_ring next_to_clean %u, cmpl_stat_cidx %u, intr_state %u, cmpl_ring->count %u (rx_packets %lld)",
	//	qid,cmpl_stat.pidx, color_stat, cmpl_ring->next_to_clean,
	//	cmpl_stat.cidx, cmpl_stat.intr_state, cmpl_ring->count,priv->netdev_stats.rx_packets);
	//pr_info_debug(
	//	"c2h_cmpl pkt_id %u, pkt_len %u, error %u, color %u cmpl_ring->color:%u",
	//	cmpl.pkt_id, cmpl.pkt_len, cmpl.err, cmpl.color,
	//	cmpl_ring->color);
	/* Color of completion entries and completion ring are initialized to 0
	 * and 1 respectively.  When an entry is filled, it has a color bit of
	 * 1, thus making it the same as the completion ring color.  A different
	 * color indicates that we are done with the current batch.  When the
	 * ring index wraps around, the color flips in both software and
	 * hardware.  Therefore, it becomes that completion entries are filled
	 * with a color 0, and completion ring has a color 0 as well.
	 */
	if (cmpl.color != cmpl_ring->color) {
		pr_info_debug(
				"color mismatch1: cmpl.color %u, cmpl_ring->color %u  cmpl_stat_color %u",
				cmpl.color, cmpl_ring->color, color_stat);
		if (debug)
			netdev_info(
				q->netdev,
				"color mismatch1: cmpl.color %u, cmpl_ring->color %u  cmpl_stat_color %u",
				cmpl.color, cmpl_ring->color, color_stat);
	}

	if (cmpl.err == 1) {
			pr_info_debug(
				    "completion error detected in cmpl entry!");
		if (debug)
			netdev_info(q->netdev,
				    "completion error detected in cmpl entry!");
		// todo: need to handle the error ...
		onic_qdma_clear_error_interrupt(priv->hw.qdma);
	}

	// main processing loop for rx_poll
        // main processing loop for rx_poll
	// kernel drop 37   Mpps
	// xdp drop    33.3 Mpps  (prefetchw)
	// xdp drop      21 Mpps  (NO prefetchw)
	// xdp pass     6.2 Mpps  (prefetchw + off)
	// xdp pass     4.6 Mpps  (NO prefetchw)
	// kernel pass  4.6 Mpps  (prefetchw +off)
	// kernel pass  3.8 Mpps  (NO prefetchw)
	//
	//
	// Batch
	// kernel pass   4.3 Mpps  (prefetchw +off)
	// xdp drop     35.5 Mpps  (prefetchw +off)
	// xdp pass      4.3 Mpps  (prefetchw +off)

	//pr_info("before while\n");
	//pr_info("queue id: %u\n", qid);
	//pr_info("next_to_clean: %u\n", cmpl_ring->next_to_clean);
	//pr_info("pidx: %u\n", cmpl_stat.pidx);
	//pr_info("next_to_clean - pidx: %u\n", cmpl_stat.pidx - cmpl_ring->next_to_clean);
	while (cmpl_ring->next_to_clean != cmpl_stat.pidx) {
		//pr_info("In while\n");
		// PIDX of completion ring is written by the NIC
		// we process RX packets until we catch up with the PIDX
		//pr_info("next_to_clean: %u\n", cmpl_ring->next_to_clean);
		//pr_info("pidx: %u\n", cmpl_stat.pidx);
		//pr_info("next_to_clean - pidx: %u\n", cmpl_stat.pidx - cmpl_ring->next_to_clean);
		// If we have only one packet in the queue, we don't process it
		// We need at least 2 packets to process them in batch
		// Return from the napi signaling that all packets have been processed
		struct onic_rx_buffer	*buf, *buf_following;
		void* buf_array[4];
		struct sk_buff		*skb;
		struct bpf_prog		*xdp_prog;
		int    len;
		u8 *data;
		u8 *metadata = NULL;
		u8 new_bitmap = 0;
		u32 processed_len = 0;

		process_single_packet = 0;
		xdp_prog = READ_ONCE(desc_ring->xdp_prog);

		// getting current rx descriptor
		rx_desc = (desc_ring->desc + sizeof(struct qdma_c2h_st_desc) * desc_ring->next_to_clean);
		struct qdma_c2h_st_desc *curr_desc = (struct qdma_c2h_st_desc *)rx_desc;


		buf = &q->buffer[desc_ring->next_to_clean];
		buf_following = &q->buffer[(desc_ring->next_to_clean + 1) % onic_ring_get_real_count(desc_ring)];

		if (priv->metadata_en) {			// Compute amoub
			// Compute amount of processable packets
			uint32_t amoub = 0;
			if (cmpl_stat.pidx >= cmpl_ring->next_to_clean)
				amoub = cmpl_stat.pidx - cmpl_ring->next_to_clean;
			else {
				//TODO: still check if we have enough packets to process in batch
				pr_info_debug("Ring wrapped, go to process_single_packet\n");
				pr_info_debug("cmpl_stat.pidx: %u\n", cmpl_stat.pidx);
				pr_info_debug("cmpl_ring->next_to_clean: %u\n", cmpl_ring->next_to_clean);
				// need to process packets one by one since pages are not contiguous
				process_single_packet = 1;
				//vlad che prova a rompere cose
				old_batch_size=batch_size;
				batch_size = 1;
				goto danni;
				// goto process_single_packet;
			}
			if (amoub < batch_size) {
				//pr_info_debug("Not enough packets to process in batch, skipped\n");
				//pr_info_debug("packets available: %u\n", amoub);
				skipped = 1;
				break;
			} else {
				if (cmpl_ring->next_to_clean + batch_size > onic_ring_get_real_count(cmpl_ring)) {
					// If the batch is split between the end and the beginning of the ring
					// We need to process the packets one by one

					pr_info_debug("Batch split between the end and the beginning of the ring\n");
					process_single_packet = 1;
					goto process_single_packet;
				}
			}
danni:
			// Else, fill the completion pointers array
			u8* cmpl_ptr;
			pr_info_debug("Processing batch of packets, cmpl pointers\n");
			for (int i = 0; i < batch_size; i++) {
				cmpl_ptr = cmpl_ring->desc + (QDMA_C2H_CMPL_SIZE * ((cmpl_ring->next_to_clean + i) % onic_ring_get_real_count(cmpl_ring)));
				qdma_unpack_c2h_cmpl(&cmpl_array[i], cmpl_ptr);
			}
		}

		if (priv->metadata_en) {
			for (int i = 0; i < batch_size; i++) {
				rx_desc_array[i] = (desc_ring->desc + sizeof(struct qdma_c2h_st_desc) * ((desc_ring->next_to_clean + i) % onic_ring_get_real_count(desc_ring)));
				pr_info_debug("rx_desc_array[%d]: %lx\n", i, rx_desc_array[i]);
			}

			for (int i = 0; i < batch_size; i++) {
				buf_array[i] = &q->buffer[(desc_ring->next_to_clean + i) % onic_ring_get_real_count(desc_ring)];
				pr_info_debug("buf_array[%d]: %lx\n", i, buf_array[i]);
			}
			data = (u8 *)(page_address(((struct onic_rx_buffer*)buf_array[0])->pg) + ((struct onic_rx_buffer*)buf_array[0])->offset);

			if (prefetch_enabled) {
				for (int i = 0; i < batch_size; i++) {
					prefetchw(data + i * PAGE_SIZE);
				}
			}

			len = cmpl.pkt_len;
			// Count rx packets from the metadata bitmap
			u32 all_act = 0;
			u8 *curr_data;
			int curr_len;
			u32 act;

			for (int i = 0; i < batch_size; i++) {
				metadata_header.packet_len[i] = cmpl_array[i].pkt_len;
				metadata_header.packet_bitmap |= (1 << i);
			}
			if (xdp_prog) {
				pr_info_debug("xdp_prog enabled\n");
				struct xdp_buff xdp;
				struct onic_rx_buffer* temp;

				temp = buf_array[0];
				xdp.data = page_address(temp->pg) + temp->offset;
				xdp.data_hard_start = xdp.data - XDP_PACKET_HEADROOM;
				xdp.data_meta = xdp.data - METADATA_SIZE;
				temp = buf_array[batch_size - 1];
				xdp.data_end = temp->offset + page_address(temp->pg) + cmpl_array[batch_size - 1].pkt_len;
				// Copy the metadata to the buffer
				pack_metadata_header(xdp.data_meta, metadata_header);

				// the entire bunch of packets is processed by the XDP program
				all_act = bpf_prog_run_xdp(xdp_prog, &xdp);

				// looping over responses from the XDP program
				if (debug) {
					pr_info("all_act: %x\n", all_act);
				}

			} else {
				// set XDP_PASS for all packets
				//pr_info_debug("xdp_prog disabled\n");				
				for (int i = 0; i < batch_size; i++) {
					all_act |= (all_act << 4) | XDP_PASS;
				}
			}

			// set initial data pointer
			curr_data = data;

			//pr_info("metadata_header.packet_bitmap: %x\n", metadata_header.packet_bitmap);
			for (int act_loop = 0; act_loop < batch_size; act_loop++)
			{
				//pr_info("packet %d\n", act_loop);
				curr_len = metadata_header.packet_len[act_loop];
				// Check if the corresponding bit in the bitmap is set
				// If not, skip the packet
				if (!(metadata_header.packet_bitmap & (1 << act_loop))) {
					//pr_info("skipping packet %d\n", act_loop);
					// process a single packet
					goto skip_packet;
				}
				//pr_info("packet %d\n", act_loop);
				rx_packets++;
				priv->netdev_stats.rx_packets++;
				//pr_info("act_loop: %d\n", act_loop);
				//pr_info("curr_len: %d\n", curr_len);
				xdp_drop_flag=false;
				// extract the action from the response, first 4 bits
				act = all_act & 0xF;

				if (debug) {
					pr_info("act: %x\n", act);
				}

				switch (act) {
					case XDP_PASS:
						//pr_info("XDP_PASS\n");
						desc_ring->xdp_pass++;
						delta = 0; // TODO
						// sending the packet to the network stack
						if (delta != 0) {
							pr_err("delta != 0 not implemented!!\n");
							rv = -ENOMEM;
							break;
						}
						skb = napi_alloc_skb(napi, curr_len);
						if (!skb) {
							pr_info("napi_alloc_skb failed\n");
							rv = -ENOMEM;
							break;
						}
						skb_put_data(skb, curr_data, curr_len);
						skb->protocol = eth_type_trans(skb, q->netdev);
						skb->ip_summed = CHECKSUM_NONE;
						skb_record_rx_queue(skb, qid);
						rv = napi_gro_receive(napi, skb);
						if (rv < 0) {
							netdev_err(q->netdev, "napi_gro_receive, err = %d", rv);
							break;
						}
						break;
					case XDP_TX:
						xdp_drop_flag = true;
						// Set the corresponding bit in the new bitmap
						new_bitmap |= (1 << act_loop);
						tx_packets++;
						break ;
					case XDP_ABORTED:
						trace_xdp_exception(q->netdev, xdp_prog, act);
						fallthrough;
					case XDP_DROP:
						desc_ring->xdp_drop++; 
						xdp_drop_flag=true;
						if (debug) {
							pr_info("dropped %d pkts\n", desc_ring->xdp_drop);
						}
						break;
				}
			skip_packet:
				all_act >>= 4;
				//pr_info_debug("curr_data: %lx\n", curr_data);
				curr_data = curr_data + PAGE_SIZE;
			}
			// If there's a XDP_TX packet
			if (new_bitmap) {
				// Set the new bitmap in the metadata
				metadata_header.packet_bitmap = new_bitmap;
				// Copy the metadata back to the buffer
				pack_metadata_header(metadata, metadata_header);
				// Send the packet back to the NIC
				// TODO: MODIFY
				//onic_xmit_xdp_frame_differed(q->netdev, qid, metadata, cmpl.pkt_len, buf, curr_desc->dst_addr);		
			}
			//vlad che fa danni
			if(process_single_packet){
				batch_size=old_batch_size;
			}
		} else {
process_single_packet:
			pr_info_debug("No metadata\n");
			// No metadata, single packet
			len = cmpl.pkt_len;
			data = (u8 *)(page_address(buf->pg) + buf->offset);
			rx_packets++;
			priv->netdev_stats.rx_packets++;
			u32 act;
			if (xdp_prog) {
				pr_info_debug("xdp_prog enabled\n");
				struct xdp_buff xdp;

				// if metadata is enabled, it means we have a batch of 2 packets
				// otherwise, we have a single packet
				desc_ring->xdp_packets++;

				xdp.data = page_address(buf->pg) + buf->offset; 
				xdp.data_hard_start = xdp.data - XDP_PACKET_HEADROOM;
				xdp.data_meta = xdp.data;
				xdp.data_end = xdp.data + len;

				// the entire bunch of packets is processed by the XDP program
				act = bpf_prog_run_xdp(xdp_prog, &xdp);
				act = act & 0xF;

				xdp_drop_flag=false;
				// extract the action from the response, first 4 bits

				if (debug) {
					pr_info("act: %x\n", act);
				}
			} else {
				act = XDP_PASS;
			}
			switch (act) {
				case XDP_PASS:
					//pr_info("XDP_PASS\n");
					desc_ring->xdp_pass++;
					delta = 0; // TODO
					// sending the packet to the network stack
					if (delta != 0) {
						pr_err("delta != 0 not implemented!!\n");
						rv = -ENOMEM;
						break;
					}
					skb = napi_alloc_skb(napi, len);
					if (!skb) {
						rv = -ENOMEM;
						break;
					}
					skb_put_data(skb, data, len);
					skb->protocol = eth_type_trans(skb, q->netdev);
					skb->ip_summed = CHECKSUM_NONE;
					skb_record_rx_queue(skb, qid);
					rv = napi_gro_receive(napi, skb);
					if (rv < 0) {
						netdev_err(q->netdev, "napi_gro_receive, err = %d", rv);
						break;
					}
					break ;
				case XDP_TX:
					xdp_drop_flag = true;
					onic_xmit_xdp_frame_differed(q->netdev, qid, data, len, buf, curr_desc->dst_addr);		
					// Set the corresponding bit in the new bitmap
					break ;
				case XDP_ABORTED:
					trace_xdp_exception(q->netdev, xdp_prog, act);
					fallthrough;
				case XDP_DROP:
					desc_ring->xdp_drop++; 
					xdp_drop_flag=true;
					if (debug) {
						pr_info("dropped %d pkts\n", desc_ring->xdp_drop);
					}
			}
		} 

		//pr_info("Packet processed\n");
		if (priv->metadata_en && !process_single_packet) {
			//pr_info("Incrementing desc_ring tail (metadata en)\n");
			for (int i = 0; i < batch_size; i++) {
				priv->netdev_stats.rx_bytes += cmpl_array[i].pkt_len;
			}
		} else {
			priv->netdev_stats.rx_bytes += len;
		}

		// increase rx descriptor ring tail (that "corresponds" to the CIDX 
		// of the completion ring written by the NIC)
		//pr_info("Incrementing desc_ring tail\n");
		if (priv->metadata_en && !process_single_packet) {
			//pr_info("Incrementing desc_ring tail (metadata en)\n");
			for (int i = 0; i < batch_size; i++) {
				onic_ring_increment_tail(desc_ring);
			}
		} else {
			onic_ring_increment_tail(desc_ring);
		}
		//pr_info("Tail incremented\n");

		if (debug)
			netdev_info(
				q->netdev,
				"desc_ring %u next_to_use:%u next_to_clean:%u",
				onic_ring_get_real_count(desc_ring),
				desc_ring->next_to_use,
				desc_ring->next_to_clean);
		if (onic_ring_full(desc_ring)) {
			if (debug) netdev_info(q->netdev, "desc_ring full");
		}

		if (onic_rx_high_watermark(q)) {
			if (debug) netdev_info(q->netdev, "High watermark: h = %d, t = %d",
				   desc_ring->next_to_use,
				   desc_ring->next_to_clean);
			onic_rx_refill(q);
		}

		// Increase the completion ring tail (the CIDX, 
		// which for this ring is actually managed by software)
		//pr_info("Incrementing cmpl_ring tail\n");
		if (priv->metadata_en && !process_single_packet) {
			//pr_info("Incrementing cmpl_ring tail (metadata en)\n");
			for (int i = 0; i < batch_size; i++) {
				onic_ring_increment_tail(cmpl_ring);
			}
			// We have to workon the last completion descriptor
			cmpl = cmpl_array[batch_size - 1];
		} else {
			onic_ring_increment_tail(cmpl_ring);
		}

		if (debug)
			netdev_info(
				q->netdev,
				"cmpl_ring %u next_to_use:%u next_to_clean:%u, flipped:%s",
				onic_ring_get_real_count(cmpl_ring),
				cmpl_ring->next_to_use,
				cmpl_ring->next_to_clean,
				flipped ? "true" : "false");
		if (onic_ring_full(cmpl_ring)) {
			if (debug) netdev_info(q->netdev, "cmpl_ring full");
		}
		if (cmpl.color != cmpl_ring->color) {
			if (debug)
				netdev_info(
					q->netdev,
					"part 1. cmpl_ring->next_to_clean=%u color *** old fliping *** color[%u]",
					cmpl_ring->next_to_clean,
					cmpl_ring->color);
				pr_info_debug(
					"part 1. cmpl_ring->next_to_clean=%u color *** old fliping *** color[%u]",
					cmpl_ring->next_to_clean,
					cmpl_ring->color);
			cmpl_ring->color = (cmpl_ring->color == 0) ? 1 : 0;
			flipped = 1;
		}
		cmpl_ptr = cmpl_ring->desc +
			   (QDMA_C2H_CMPL_SIZE * cmpl_ring->next_to_clean);

		if (priv->metadata_en && !process_single_packet) 
			work += batch_size;
		else
			work++;
		if (work >= budget) {
			if (debug)
				netdev_info(q->netdev,
					    "(qid %d) watchdog work %u, budget %u", qid, work,
					    budget);
			//https://docs.kernel.org/networking/napi.html
			// The poll method returns the amount of work done. If the driver still has outstanding work to do (e.g. budget was exhausted) the poll method should return exactly budget. 
			// In that case, the NAPI instance will be serviced/polled again (without the need to be scheduled).
			//napi_complete(napi);
			//napi_reschedule(napi);
			onic_set_completion_tail(priv->hw.qdma, qid,
		             cmpl_ring->next_to_clean, 0);
			goto out_of_budget;
		}

		qdma_unpack_c2h_cmpl(&cmpl, cmpl_ptr);

		if (debug)
			netdev_info(
				q->netdev,
				"c2h_cmpl(b) pkt_id %u, pkt_len %u, error %u, color %u",
				cmpl.pkt_id, cmpl.pkt_len, cmpl.err,
				cmpl.color);
	}// end while
	//pr_info("Out of while loop\n");

	if (cmpl_ring->next_to_clean == cmpl_stat.pidx) {
		napi_cmpl_rval = napi_complete_done(napi, work);
		if (debug)
			netdev_info(
				q->netdev,
				"(qid %d) next_to_clean == cmpl_stat.pidx %u, napi_complete work %u, budget %u, rval %s",
				qid,cmpl_stat.pidx, work, budget,
				napi_cmpl_rval ? "true" : "false");
		// Here we set the CIDX on the NIC
		if (napi_cmpl_rval) onic_set_completion_tail(priv->hw.qdma, qid,
					 cmpl_ring->next_to_clean, 1);
		if (debug)
			netdev_info(q->netdev, "onic_set_completion_tail to %u",cmpl_ring->next_to_clean);
	} else if (cmpl_ring->next_to_clean == 0) {
		napi_cmpl_rval = napi_complete_done(napi, work);
		if (debug) {
			netdev_info(
				q->netdev,
				"(qid %d) next_to_clean == 0, napi_complete work %u, budget %u, rval %s",
				qid,work, budget,
				napi_cmpl_rval ? "true" : "false");
			netdev_info(q->netdev,
				    "(qid %d) napi_complete work %u, budget %u, rval %s",
				    qid, work, budget,
				    napi_cmpl_rval ? "true" : "false");
		}
		if(napi_cmpl_rval) onic_set_completion_tail(priv->hw.qdma, qid,
					 cmpl_ring->next_to_clean, 1);
		if (debug)
			netdev_info(q->netdev, "onic_set_completion_tail to %u",cmpl_ring->next_to_clean);
	} else if (skipped) {
		napi_cmpl_rval = napi_complete_done(napi, work);
		if (debug) {
			netdev_info(
				q->netdev,
				"(qid %d) next_to_clean == 0, napi_complete work %u, budget %u, rval %s",
				qid,work, budget,
				napi_cmpl_rval ? "true" : "false");
			netdev_info(q->netdev,
				    "(qid %d) napi_complete work %u, budget %u, rval %s",
				    qid, work, budget,
				    napi_cmpl_rval ? "true" : "false");
		}
		if(napi_cmpl_rval) onic_set_completion_tail(priv->hw.qdma, qid,
					 cmpl_ring->next_to_clean, 1);
		if (debug)
			netdev_info(q->netdev, "onic_set_completion_tail to %u",cmpl_ring->next_to_clean);
	}

out_of_budget:
	if (debug) {
		netdev_info(q->netdev, "rx_poll is done");
		netdev_info(
			q->netdev,
			"(qid %d) rx_poll returning work %u, rx_packets %lld, rx_bytes %lld",
			qid,work, priv->netdev_stats.rx_packets,
			priv->netdev_stats.rx_bytes);

		cmpl_ptr =
			cmpl_ring->desc + QDMA_C2H_CMPL_SIZE * cmpl_ring->next_to_clean;
		qdma_unpack_c2h_cmpl(&cmpl, cmpl_ptr);
	
		netdev_info(
			q->netdev,
			"qdma_read_reg: hw_cmpl_stat.cidx %u (%x), dsc.pidx 0x%x",
			(0xffff & qdma_read_reg((struct qdma_dev *)priv->hw.qdma,
			QDMA_OFFSET_DMAP_SEL_CMPL_CIDX + (qid * 16))),
			qdma_read_reg((struct qdma_dev *)priv->hw.qdma,
			QDMA_OFFSET_DMAP_SEL_CMPL_CIDX + (qid * 16)),
			qdma_read_reg((struct qdma_dev *)priv->hw.qdma,
			QDMA_OFFSET_DMAP_SEL_C2H_DESC_PIDX + (qid * 16))
		); 
		netdev_info(
			q->netdev,
			"c2h_cmpl pkt_id %u, pkt_len %u, error %u, color %u cmpl_ring->color:%u",
			cmpl.pkt_id, cmpl.pkt_len, cmpl.err, cmpl.color,
			cmpl_ring->color);
	}
	return work;
}



static void onic_clear_tx_queue(struct onic_private *priv, u16 qid)
{
	struct onic_tx_queue *q = priv->tx_queue[qid];
	struct onic_ring *ring;
	u32 size;
	int real_count;
	int i;

	if (!q)
		return;

	onic_qdma_clear_tx_queue(priv->hw.qdma, qid);

	ring = &q->ring;
	real_count = ring->count - 1;
	size = QDMA_H2C_ST_DESC_SIZE * real_count + QDMA_WB_STAT_SIZE;
	size = ALIGN(size, PAGE_SIZE);

	for (i = 0; i < real_count; ++i) {
		if( q->buffer[i].pg)
		       __free_page(q->buffer[i].pg);	
	}

	if (ring->desc)
		dma_free_coherent(&priv->pdev->dev, size, ring->desc,
				  ring->dma_addr);
	kfree(q->buffer);
	kfree(q);
	priv->tx_queue[qid] = NULL;
}

static int onic_init_tx_queue(struct onic_private *priv, u16 qid)
{
	const u8 rngcnt_idx = 0;
	struct net_device *dev = priv->netdev;
	struct onic_tx_queue *q;
	struct onic_ring *ring;
	struct onic_qdma_h2c_param param;
	u16 vid;
	u32 size, real_count;
	int rv;
	int i;
	bool debug = 0;

	if (priv->tx_queue[qid]) {
		if (debug)
			netdev_info(dev, "Re-initializing TX queue %d", qid);
		onic_clear_tx_queue(priv, qid);
	}

	q = kzalloc(sizeof(struct onic_tx_queue), GFP_KERNEL);
	if (!q)
		return -ENOMEM;

	/* evenly assign to TX queues available vectors */
	vid = qid % priv->num_q_vectors;

	q->netdev = dev;
	q->vector = priv->q_vector[vid];
	q->qid = qid;

	ring = &q->ring;
	ring->count = onic_ring_count(rngcnt_idx);
	real_count = ring->count - 1;
	pr_info("TX real_count: %d\n", real_count);

	/* allocate DMA memory for TX descriptor ring */
	size = QDMA_H2C_ST_DESC_SIZE * real_count + QDMA_WB_STAT_SIZE;
	size = ALIGN(size, PAGE_SIZE);
	ring->desc = dma_alloc_coherent(&priv->pdev->dev, size, &ring->dma_addr,
					GFP_KERNEL);
	if (!ring->desc) {
		rv = -ENOMEM;
		goto clear_tx_queue;
	}
	memset(ring->desc, 0, size);
	ring->wb = ring->desc + QDMA_H2C_ST_DESC_SIZE * real_count;
	ring->next_to_use = 0;
	ring->next_to_clean = 0;
	ring->color = 0;

	/* initialize TX buffers */
	q->buffer =
		kcalloc(real_count, sizeof(struct onic_tx_buffer), GFP_KERNEL);
	if (!q->buffer) {
		rv = -ENOMEM;
		goto clear_tx_queue;
	}

	/* alloc pages */
	for (i = 0; i < real_count; ++i) {
		struct page *pg = dev_alloc_pages(0);

		if (!pg) {
			rv = -ENOMEM;
			goto clear_tx_queue;
		}

		q->buffer[i].pg = pg;
	}

	/* initialize QDMA H2C queue */
	param.rngcnt_idx = rngcnt_idx;
	param.dma_addr = ring->dma_addr;
	param.vid = vid;
	rv = onic_qdma_init_tx_queue(priv->hw.qdma, qid, &param);
	if (rv < 0)
		goto clear_tx_queue;

	priv->tx_queue[qid] = q;
	return 0;

clear_tx_queue:
	onic_clear_tx_queue(priv, qid);
	return rv;
}

static void onic_clear_rx_queue(struct onic_private *priv, u16 qid)
{
	struct onic_rx_queue *q = priv->rx_queue[qid];
	struct onic_ring *ring;
	u32 size;
	int real_count;
	int i;

	if (!q)
		return;

	onic_qdma_clear_rx_queue(priv->hw.qdma, qid);

	napi_disable(&q->napi);
	netif_napi_del(&q->napi);

	ring = &q->desc_ring;
	real_count = ring->count - 1;
	size = QDMA_C2H_ST_DESC_SIZE * real_count + QDMA_WB_STAT_SIZE;
	size = ALIGN(size, PAGE_SIZE);
	ring->xdp_prog = NULL;

	for (i = 0; i < real_count; ++i) {
		if( q->buffer[i].pg)
		       __free_page(q->buffer[i].pg);	
	}

	if (ring->desc)
		dma_free_coherent(&priv->pdev->dev, size, ring->desc,
				  ring->dma_addr);

	ring = &q->cmpl_ring;
	real_count = ring->count - 1;
	size = QDMA_C2H_CMPL_SIZE * real_count + QDMA_C2H_CMPL_STAT_SIZE;
	size = ALIGN(size, PAGE_SIZE);

	ring->xdp_prog = NULL;
	if (ring->desc)
		dma_free_coherent(&priv->pdev->dev, size, ring->desc,
				  ring->dma_addr);



	kfree(q->buffer);
	kfree(q);
	priv->rx_queue[qid] = NULL;
}

static int onic_init_rx_queue(struct onic_private *priv, u16 qid)
{
	// 8 was 13
	const u8 bufsz_idx = 13;
	const u8 desc_rngcnt_idx = 13;
	//const u13 cmpl_rngcnt_idx = 15;
	const u8 cmpl_rngcnt_idx = 13;
	struct net_device *dev = priv->netdev;
	struct onic_rx_queue *q;
	struct onic_ring *ring;
	struct onic_qdma_c2h_param param;
	u16 vid;
	u32 size, real_count;
	int i, rv;
	bool debug = 0;

	if (priv->rx_queue[qid]) {
		if (debug)
			netdev_info(dev, "Re-initializing RX queue %d", qid);
		onic_clear_rx_queue(priv, qid);
	}

	q = kzalloc(sizeof(struct onic_rx_queue), GFP_KERNEL);
	if (!q)
		return -ENOMEM;

	/* evenly assign to RX queues available vectors */
	vid = qid % priv->num_q_vectors;

	q->netdev = dev;
	q->vector = priv->q_vector[vid];
	q->qid = qid;

	/* allocate DMA memory for RX descriptor ring */
	ring = &q->desc_ring;
	ring->count = onic_ring_count(desc_rngcnt_idx);
	real_count = ring->count - 1;

	size = QDMA_C2H_ST_DESC_SIZE * real_count + QDMA_WB_STAT_SIZE;
	size = ALIGN(size, PAGE_SIZE);
	ring->desc = dma_alloc_coherent(&priv->pdev->dev, size, &ring->dma_addr,
					GFP_KERNEL);
	if (!ring->desc) {
		rv = -ENOMEM;
		goto clear_rx_queue;
	}
	memset(ring->desc, 0, size);
	ring->wb = ring->desc + QDMA_C2H_ST_DESC_SIZE * real_count;
	ring->next_to_use = 0;
	ring->next_to_clean = 0;
	ring->color = 0;
	ring->xdp_prog = priv->xdp_prog;

	/* initialize RX buffers */
	q->buffer =
		kcalloc(real_count, sizeof(struct onic_rx_buffer), GFP_KERNEL);
	if (!q->buffer) {
		rv = -ENOMEM;
		goto clear_rx_queue;
	}

	//u32 rounded_real_count = roundup_pow_of_two(real_count);
	//pr_info("Rounded real count: %u\n", rounded_real_count);
	struct page *temp;
	//pr_info("Page physical address: %lx\n", page_to_phys(temp));
	//pr_info("Page virtual address: %lx\n", page_address(temp));
	//pr_info("Temp pointer: %p\n", temp);

	//pr_info("ilog2(rounded_real_count): %u\n", ilog2(rounded_real_count));
	for (i = 0; i < real_count; ++i) {
		//struct page *pg = dev_alloc_pages(0);
		if (i % 256 == 0) {
			temp = dev_alloc_pages(8);
			if (!temp) {
				pr_err("Failed to allocate pages\n");
				rv = -ENOMEM;
				goto clear_rx_queue;
			}
		}
		struct page *pg = &temp[i % 256];

		if (!pg) {
			pr_info("Failed to allocate page\n");
			rv = -ENOMEM;
			goto clear_rx_queue;
		}

		q->buffer[i].pg = pg;
		q->buffer[i].offset = XDP_PACKET_HEADROOM;  
	}

	/* map pages and initialize descriptors */
	// Get the power of 2 greater than or equal to real_count
	// This is the number of descriptors that will be used
	// to receive packets
	// Allocate all pages contiguously
	// This is done to avoid the need to map each page separately
	// and to avoid the need to map each page separately
	
	for (i = 0; i < real_count; ++i) {
		u8 *desc_ptr = ring->desc + QDMA_C2H_ST_DESC_SIZE * i;
		struct qdma_c2h_st_desc desc;
		struct page *pg = q->buffer[i].pg;
		unsigned int offset = q->buffer[i].offset;

		//desc.dst_addr = dma_map_page(&priv->pdev->dev, pg, 0, PAGE_SIZE,
		//			     DMA_FROM_DEVICE);
		// Map bidirectionally for XDP
		desc.dst_addr = dma_map_page(&priv->pdev->dev, pg, 0, PAGE_SIZE,
					     DMA_BIDIRECTIONAL);
		// Print page physical address, virtual address and dma address
		//pr_info("Page physical address: %lx\n", page_to_phys(pg));
		//pr_info("Page virtual address: %lx\n", page_address(pg));
		//pr_info("DMA address: %llx\n", desc.dst_addr);
		if ((i % 256) != 0) {
			// Print the difference between the virtual addresses of the current page and the previous page
			//pr_info("Difference between virtual addresses: %lx\n", page_address(pg) - page_address(q->buffer[i-1].pg));
			// Check if the difference is exactly the size of a page
			if (page_address(pg) - page_address(q->buffer[i-1].pg) != PAGE_SIZE) {
				pr_err("Pages are not contiguous\n");
				rv = -ENOMEM;
				goto clear_rx_queue;
			}
		}
		desc.dst_addr += offset;

		qdma_pack_c2h_st_desc(desc_ptr, &desc);
	}

	/* allocate DMA memory for completion ring */
	ring = &q->cmpl_ring;
	ring->count = onic_ring_count(cmpl_rngcnt_idx);
	real_count = ring->count - 1;

	size = QDMA_C2H_CMPL_SIZE * real_count + QDMA_C2H_CMPL_STAT_SIZE;
	size = ALIGN(size, PAGE_SIZE);
	ring->desc = dma_alloc_coherent(&priv->pdev->dev, size, &ring->dma_addr,
					GFP_KERNEL);
	if (!ring->desc) {
		rv = -ENOMEM;
		goto clear_rx_queue;
	}
	memset(ring->desc, 0, size);
	ring->wb = ring->desc + QDMA_C2H_CMPL_SIZE * real_count;
	ring->next_to_use = 0;
	ring->next_to_clean = 0;
	ring->color = 1;
	ring->xdp_prog = priv->xdp_prog;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,1,0)
	netif_napi_add(dev, &q->napi, onic_rx_poll);
#else
	netif_napi_add(dev, &q->napi, onic_rx_poll, 64);
#endif
	napi_enable(&q->napi);

	/* initialize QDMA C2H queue */
	param.bufsz_idx = bufsz_idx;
	param.desc_rngcnt_idx = desc_rngcnt_idx;
	param.cmpl_rngcnt_idx = cmpl_rngcnt_idx;
	param.cmpl_desc_sz = 0;
	param.desc_dma_addr = q->desc_ring.dma_addr;
	param.cmpl_dma_addr = q->cmpl_ring.dma_addr;
	param.vid = vid;
	if (debug)
		netdev_info(
			dev,
			"bufsz_idx %u, desc_rngcnt_idx %u, cmpl_rngcnt_idx %u, desc_dma_addr 0x%llx, cmpl_dma_addr 0x%llx, vid %d",
			bufsz_idx, desc_rngcnt_idx, cmpl_rngcnt_idx,
			q->desc_ring.dma_addr, q->cmpl_ring.dma_addr, vid);

	rv = onic_qdma_init_rx_queue(priv->hw.qdma, qid, &param);
	if (rv < 0)
		goto clear_rx_queue;

	/* fill RX descriptor ring with a few descriptors */
	q->desc_ring.next_to_use = ONIC_RX_DESC_STEP;
	onic_set_rx_head(priv->hw.qdma, qid, q->desc_ring.next_to_use);
	onic_set_completion_tail(priv->hw.qdma, qid, 0, 1);

	priv->rx_queue[qid] = q;
	return 0;

clear_rx_queue:
	onic_clear_rx_queue(priv, qid);
	return rv;
}

static int onic_init_tx_resource(struct onic_private *priv)
{
	struct net_device *dev = priv->netdev;
	int qid, rv;

	for (qid = 0; qid < priv->num_tx_queues; ++qid) {
		rv = onic_init_tx_queue(priv, qid);
		if (!rv)
			continue;

		netdev_err(dev, "onic_init_tx_queue %d, err = %d", qid, rv);
		goto clear_tx_resource;
	}

	return 0;

clear_tx_resource:
	while (qid--)
		onic_clear_tx_queue(priv, qid);
	return rv;
}

static int onic_init_rx_resource(struct onic_private *priv)
{
	struct net_device *dev = priv->netdev;
	int qid, rv;

	for (qid = 0; qid < priv->num_rx_queues; ++qid) {
		rv = onic_init_rx_queue(priv, qid);
		if (!rv)
			continue;

		netdev_err(dev, "onic_init_rx_queue %d, err = %d", qid, rv);
		goto clear_rx_resource;
	}

	return 0;

clear_rx_resource:
	while (qid--)
		onic_clear_rx_queue(priv, qid);
	return rv;
}

int onic_open_netdev(struct net_device *dev)
{
	struct onic_private *priv = netdev_priv(dev);
	int rv;

	rv = onic_init_tx_resource(priv);
	if (rv < 0)
		goto stop_netdev;

	rv = onic_init_rx_resource(priv);
	if (rv < 0)
		goto stop_netdev;

	netif_tx_start_all_queues(dev);
	netif_carrier_on(dev);
	return 0;

stop_netdev:
	onic_stop_netdev(dev);
	return rv;
}

int onic_stop_netdev(struct net_device *dev)
{
	struct onic_private *priv = netdev_priv(dev);
	int qid;

	/* stop sending */
	netif_carrier_off(dev);
	netif_tx_stop_all_queues(dev);

	for (qid = 0; qid < priv->num_tx_queues; ++qid)
		onic_clear_tx_queue(priv, qid);
	for (qid = 0; qid < priv->num_rx_queues; ++qid)
		onic_clear_rx_queue(priv, qid);

	return 0;
}

netdev_tx_t onic_xmit_xdp_frame_differed(struct net_device *dev, u16 qid, unsigned char* data, unsigned int len, struct onic_rx_buffer *buf, dma_addr_t dma_addr)
{
	struct onic_private *priv = netdev_priv(dev);
	struct onic_tx_queue *q;
	struct onic_ring *ring;
	struct qdma_h2c_st_desc desc;
	u8 *desc_ptr;
	static uint64_t send_counter = 0;
	//int rv;

	bool debug = 1;
	q = priv->tx_queue[qid];
	ring = &q->ring;

	onic_tx_clean(q);

	if (onic_ring_full(ring)) {
		if (debug)
			netdev_info(dev, "ring is full");
		return NETDEV_TX_BUSY;
	}
	
	// use for further cleaning
	q->buffer[ring->next_to_use].pg = buf->pg;


	//dma_addr = dma_map_single(&priv->pdev->dev, data, len, DMA_TO_DEVICE);

	//if (unlikely(dma_mapping_error(&priv->pdev->dev, dma_addr))) {
	//	if (debug)
	//		netdev_info(dev, "dma_mapping_error");
	//	priv->netdev_stats.tx_dropped++;
	//	priv->netdev_stats.tx_errors++;
	//	return 0;
	//}

	desc_ptr = ring->desc + QDMA_H2C_ST_DESC_SIZE * ring->next_to_use;
	desc.len = len;
	desc.src_addr = dma_addr;
	desc.metadata = len;
	qdma_pack_h2c_st_desc(desc_ptr, &desc);

	q->buffer[ring->next_to_use].skb = NULL; 
	q->buffer[ring->next_to_use].dma_addr = dma_addr;
	q->buffer[ring->next_to_use].len = len;

	priv->netdev_stats.tx_packets++;
	priv->netdev_stats.tx_bytes += len;
	
	onic_ring_increment_head(ring);
	send_counter++;	
	if (onic_ring_full(ring) || !netdev_xmit_more()) {
		if (!send_counter_enabled || (send_counter % send_counter_batch) == 0) {
			wmb();
			onic_set_tx_head(priv->hw.qdma, qid, ring->next_to_use);
		}
	}
	return 0;
//#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 3, 0)
//	if (onic_ring_full(ring) || !netdev_xmit_more()) {
//#elif defined(RHEL_RELEASE_CODE) 
//#if RHEL_RELEASE_CODE >= RHEL_RELEASE_VERSION(8, 1)
//        if (onic_ring_full(ring) || !netdev_xmit_more()) {
//#endif
//#else
//	if (onic_ring_full(ring) || !skb->xmit_more) {
//#endif
//		wmb();
//		onic_set_tx_head(priv->hw.qdma, qid, ring->next_to_use);
//	}

}

netdev_tx_t onic_xmit_xdp_frame(struct net_device *dev, unsigned char* data, unsigned int len)
{
	struct onic_private *priv = netdev_priv(dev);
	struct onic_tx_queue *q;
	struct onic_ring *ring;
	struct qdma_h2c_st_desc desc;
	u16 qid = 0; //priv->num_tx_queues-1; //skb->queue_mapping;
	dma_addr_t dma_addr;
	u8 *desc_ptr;
	int rv;
	bool debug = false;

	q = priv->tx_queue[qid];
	ring = &q->ring;

	onic_tx_clean(q);

	if (onic_ring_full(ring)) {
		if (debug)
			netdev_info(dev, "ring is full");
		return NETDEV_TX_BUSY;
	}

	//TODO: check if we need to pad the packet
	/* minimum Ethernet packet length is 60 */
	//rv = skb_put_padto(skb, ETH_ZLEN);

	//if (rv < 0)
	//	netdev_err(dev, "skb_put_padto failed, err = %d", rv);

	dma_addr = dma_map_single(&priv->pdev->dev, data, len, DMA_TO_DEVICE);

	if (unlikely(dma_mapping_error(&priv->pdev->dev, dma_addr))) {
		//dev_kfree_skb(skb);
		priv->netdev_stats.tx_dropped++;
		priv->netdev_stats.tx_errors++;
		return 0;
	}

	desc_ptr = ring->desc + QDMA_H2C_ST_DESC_SIZE * ring->next_to_use;
	desc.len = len;
	desc.src_addr = dma_addr;
	desc.metadata = len;
	qdma_pack_h2c_st_desc(desc_ptr, &desc);

	q->buffer[ring->next_to_use].skb = NULL; 
	q->buffer[ring->next_to_use].dma_addr = dma_addr;
	q->buffer[ring->next_to_use].len = len;

	priv->netdev_stats.tx_packets++;
	priv->netdev_stats.tx_bytes += len;
	
	onic_ring_increment_head(ring);
	wmb();
	onic_set_tx_head(priv->hw.qdma, qid, ring->next_to_use);
	
	return 0;
}

#define pr_info_only_qid(qid, fmt, ...) 
//	if (qid == 2) \
//		pr_info(fmt, ##__VA_ARGS__) \

netdev_tx_t onic_xmit_frame(struct sk_buff *skb, struct net_device *dev)
{
	struct onic_private *priv = netdev_priv(dev);
	struct onic_tx_queue *q;
	struct onic_ring *ring;
	struct qdma_h2c_st_desc desc;
	u16 qid = skb->queue_mapping;
	dma_addr_t dma_addr;
	u8 *desc_ptr;
	int rv;
	bool debug = 0;

	q = priv->tx_queue[qid];
	ring = &q->ring;

	pr_info_only_qid(qid, "Sending packet on queue %d\n", qid);
	onic_tx_clean(q);

	if (onic_ring_full(ring)) {
		pr_info_only_qid(qid, "ERROR: Ring is full, queue: %d\n", qid);
		if (debug)
			netdev_info(dev, "ring is full");
		return NETDEV_TX_BUSY;
	}

	/* minimum Ethernet packet length is 60 */
	rv = skb_put_padto(skb, ETH_ZLEN);

	if (rv < 0)
		netdev_err(dev, "skb_put_padto failed, err = %d", rv);

	pr_info_only_qid(qid, "Packet length: %d\n", skb->len);
	dma_addr = dma_map_single(&priv->pdev->dev, skb->data, skb->len,
				  DMA_TO_DEVICE);
	pr_info_only_qid(qid, "DMA address: %llx\n", dma_addr);

	if (unlikely(dma_mapping_error(&priv->pdev->dev, dma_addr))) {
		pr_err("dma_mapping_error\n");
		dev_kfree_skb(skb);
		priv->netdev_stats.tx_dropped++;
		priv->netdev_stats.tx_errors++;
		return NETDEV_TX_OK;
	}

	desc_ptr = ring->desc + QDMA_H2C_ST_DESC_SIZE * ring->next_to_use;
	desc.len = skb->len;
	desc.src_addr = dma_addr;
	desc.metadata = skb->len;
	qdma_pack_h2c_st_desc(desc_ptr, &desc);

	q->buffer[ring->next_to_use].skb = skb;
	q->buffer[ring->next_to_use].dma_addr = dma_addr;
	q->buffer[ring->next_to_use].len = skb->len;

	priv->netdev_stats.tx_packets++;
	priv->netdev_stats.tx_bytes += skb->len;

	onic_ring_increment_head(ring);
	pr_info_only_qid(qid, "Setting TX head\n");

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 3, 0)
	if (onic_ring_full(ring) || !netdev_xmit_more()) {
#elif defined(RHEL_RELEASE_CODE) 
#if RHEL_RELEASE_CODE >= RHEL_RELEASE_VERSION(8, 1)
        if (onic_ring_full(ring) || !netdev_xmit_more()) {
#endif
#else
	if (onic_ring_full(ring) || !skb->xmit_more) {
#endif
		pr_info_only_qid(qid, "Ring is full\n");
		wmb();
		pr_info_only_qid(qid, "qid: %d, next_to_use: %d\n", qid, ring->next_to_use);
		onic_set_tx_head(priv->hw.qdma, qid, ring->next_to_use);
	}

	pr_info_only_qid(qid, "Packet sent\n");
	return NETDEV_TX_OK;
}

int onic_set_mac_address(struct net_device *dev, void *addr)
{
	struct sockaddr *saddr = addr;
	u8 *dev_addr = saddr->sa_data;
	if (!is_valid_ether_addr(saddr->sa_data))
		return -EADDRNOTAVAIL;

	netdev_info(dev, "Set MAC address to %02x:%02x:%02x:%02x:%02x:%02x",
			dev_addr[0], dev_addr[1], dev_addr[2],
			dev_addr[3], dev_addr[4], dev_addr[5]);
	eth_hw_addr_set(dev, dev_addr);
	return 0;
}

int onic_do_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd)
{
	return 0;
}

int onic_change_mtu(struct net_device *dev, int mtu)
{
	netdev_info(dev, "Requested MTU = %d", mtu);
	return 0;
}

inline void onic_get_stats64(struct net_device *dev,
			     struct rtnl_link_stats64 *stats)
{
	struct onic_private *priv = netdev_priv(dev);

	stats->tx_packets = priv->netdev_stats.tx_packets;
	stats->tx_bytes = priv->netdev_stats.tx_bytes;
	stats->rx_packets = priv->netdev_stats.rx_packets;
	stats->rx_bytes = priv->netdev_stats.rx_bytes;
	stats->tx_dropped = priv->netdev_stats.tx_dropped;
	stats->tx_errors = priv->netdev_stats.tx_errors;
}

