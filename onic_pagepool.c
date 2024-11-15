#include "onic_pagepool.h"
#include <linux/netdevice.h>
#include <linux/pci.h>


//TODO:
// 1. compare and swap to get a page from the pool
// 2. implement pagepool_refill batching the allocation of pages

static pagepool_entry_t pagepool_buffer[PAGEPOOL_SIZE];
static int first_free_page;
DEFINE_MUTEX(pagepool_lock);
// index of the next page to be allocated
static int pidx = 0;
// index of the next page to be consumed
static int cidx = 0;
static struct task_struct* refill_thread = NULL; 
static struct onic_private *priv_saved;



int pagepool_init(struct onic_private *priv)
{
	priv_saved = priv;
	cidx = 0;
	int i;
	for (i = 0; i < PAGEPOOL_SIZE; i++) {
		pagepool_buffer[i].page = dev_alloc_pages(0);
		if (!pagepool_buffer[i].page) {
			printk(KERN_ERR "Failed to allocate page\n");
			return -ENOMEM;
		}
		// Map the page to a dma address
		pagepool_buffer[i].dma_addr = dma_map_page(&priv->pdev->dev, pagepool_buffer[i].page, 0, PAGE_SIZE, DMA_BIDIRECTIONAL);
		if (pagepool_buffer[i].dma_addr == DMA_MAPPING_ERROR) {
			printk(KERN_ERR "Failed to map page\n");
			__free_page(pagepool_buffer[i].page);
			return -ENOMEM;
		}
	}
	// start the refill thread
	refill_thread = kthread_run(pagepool_refill, priv, "pagepool_refill");
	get_task_struct(refill_thread);
	wake_up_process(refill_thread);
	if (IS_ERR(refill_thread)) {
		printk(KERN_ERR "Failed to start pagepool_refill thread\n");
		return PTR_ERR(refill_thread);
	}

	pidx = 0;
	return 0;
}

void pagepool_exit(void)
{
	int i;
	printk(KERN_INFO "Exiting pagepool\n");
	// stop the refill thread
	if (refill_thread) {
		printk(KERN_INFO "Stopping refill thread\n");
		kthread_stop(refill_thread);
		put_task_struct(refill_thread);
	}
	// free all the pages
	printk(KERN_INFO "Freeing all pages\n");
	for (i = 0; i < PAGEPOOL_SIZE; i++) {
		if (pagepool_buffer[i].page) {
			// Unmap the page
			printk(KERN_INFO "Unmapping page %d\n", i);
			dma_unmap_page(&priv_saved->pdev->dev, pagepool_buffer[i].dma_addr, PAGE_SIZE, DMA_BIDIRECTIONAL);
			printk(KERN_INFO "Freeing page %d\n", i);
			__free_page(pagepool_buffer[i].page);
		}
	}
	//mutex_destroy(&pagepool_lock);
	// stop the refill thread
}

// kthread fuction to refill the pagepool
int pagepool_refill(void* data) {
	// size to be refilled
	struct onic_private *priv = (struct onic_private*)data;
	while (true) {
		int size = 0;
		// pidx == cidx means the pagepool is full
		if (pidx != cidx) {
			if (pidx > cidx) {
				size = PAGEPOOL_SIZE - (pidx - cidx);
			} else {
				size = cidx - pidx;
			}
		}
		if (size >= PAGEPOOL_REFILL_THRESHOLD) {
			//mutex_lock(&pagepool_lock);
			int i;
			for (i = 0; i < size; i++) {
				pagepool_buffer[pidx].page = dev_alloc_pages(0);
				if (!pagepool_buffer[pidx].page) {
					printk(KERN_ERR "Failed to allocate page\n");
					break;
					//mutex_unlock(&pagepool_lock);
					//return -ENOMEM;
				}
				// Map the page to a dma address
				pagepool_buffer[pidx].dma_addr = dma_map_page(&priv->pdev->dev, pagepool_buffer[pidx].page, 0, PAGE_SIZE, DMA_BIDIRECTIONAL);
				if (pagepool_buffer[pidx].dma_addr == DMA_MAPPING_ERROR) {
					printk(KERN_ERR "Failed to map page\n");
					__free_page(pagepool_buffer[pidx].page);
					pagepool_buffer[pidx].page = NULL;
					break;
					//mutex_unlock(&pagepool_lock);
					//return -ENOMEM;
				}
				pidx = (pidx + 1) % PAGEPOOL_SIZE;
			}
			//mutex_unlock(&pagepool_lock);
		}
		msleep(100);
	}
	return 0;
}

pagepool_entry_t pagepool_get(struct onic_private *priv)
{

	while (pidx == cidx && pagepool_buffer[pidx].page == NULL) {
	}
	pagepool_entry_t ret = pagepool_buffer[cidx];
	cidx = (cidx + 1) % PAGEPOOL_SIZE;
	return ret;
}
