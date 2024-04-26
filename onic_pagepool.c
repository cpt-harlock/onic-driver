/*
#include "onic_pagepool.h"

static pagepool_entry_t pagepool_buffer[PAGEPOOL_SIZE];
static int first_free_page;
DEFINE_MUTEX(pagepool_lock);

int pagepool_init(void)
{
	first_free_page = 0;
	first_used_page = -1;
	int i;
	for (i = 0; i < PAGEPOOL_SIZE; i++) {
		pagepool_buffer[i].page = dev_alloc_pages(0);
		pagepool_buffer[i].used = false;
		if (!pagepool_buffer[i].page) {
			printk(KERN_ERR "Failed to allocate page\n");
			return -ENOMEM;
		}
	}
	mutex_init(&pagepool_lock);
	return 0;
}

void pagepool_free_page(struct page *page)
{
	int i;
	for (i = 0; i < PAGEPOOL_SIZE; i++) {
		if (pagepool_buffer[i].page == page) {
			pagepool_buffer[i].used = false;
			break;
		}
	}
	return;
}

struct page *pagepool_get_page(void)
{
	mutex_lock(&pagepool_lock);
	if (!pagepool_buffer[first_free_page].used) {
		pagepool_buffer[first_free_page].used = true;
		first_free_page = (first_free_page + 1) % PAGEPOOL_SIZE;
		mutex_unlock(&pagepool_lock);
		return pagepool_buffer[first_free_page].page;
	} else {
		// look for a free page 
		int i = 0;
		int index;
		for(i = 0; i < PAGEPOOL_SIZE; i++) {
			index = (i+first_free_page+1)%PAGEPOOL_SIZE;
			if (!pagepool_buffer[index].used) {
				pagepool_buffer[index].used = true;
				first_free_page = index + 1;
				mutex_unlock(&pagepool_lock);
				return pagepool_buffer[index].page;
			}
		}
		mutex_unlock(&pagepool_lock);
		return NULL;
	}
	mutex_unlock(&pagepool_lock);
	return NULL;
}
*/
