#ifndef ONIC_PAGEPOOL_H
#define ONIC_PAGEPOOL_H
#include <linux/types.h>
#define PAGEPOOL_SIZE 1024
#define PAGEPOOL_REFILL_THRESHOLD 128

typedef struct pagepool_entry {
	struct page* page;
	dma_addr_t dma_addr;
} pagepool_entry_t;

int pagepool_init(void);
struct pagepool_entry pagepool_get(void);
void pagepool_exit(void);
int pagepool_refill(void);
#endif
