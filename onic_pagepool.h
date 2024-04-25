#define PAGEPOOL_SIZE 1024

typedef struct pagepool_entry {
	struct page* page;
	bool used;
} pagepool_entry_t;

int pagepool_init(void);
struct page* pagepool_get_page(void);
void pagepool_free_page(struct page* page);
