#ifndef ONIC_PAGEPOOL_H
#define ONIC_PAGEPOOL_H
#include <linux/types.h>
#include <linux/cpumask.h>
#include "onic.h"
#define PAGEPOOL_SIZE 1024
#define PAGEPOOL_REFILL_THRESHOLD 128

typedef struct pagepool_entry {
	struct page* page;
	dma_addr_t dma_addr;
} pagepool_entry_t;

int pagepool_init(struct onic_private*);
pagepool_entry_t pagepool_get(struct onic_private*);
void pagepool_exit(void);
int pagepool_refill(void* data);
#endif
