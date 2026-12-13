#ifndef MEMORY_H
#define MEMORY_H

void bitmap_set(int bit);
void* pmm_alloc_block();
void pmm_free_block(void* physical_address);
void init_paging(unsigned int framebuffer_addr);

// --- DİNAMİK BELLEK (HEAP) YAPILARI ---
struct block_header {
    unsigned int size;         // Bloğun içindeki kullanılabilir veri boyutu
    int is_free;               // 1 ise boş, 0 ise kullanımda
    struct block_header* next; // Listedeki bir sonraki bloğun adresi
};

extern unsigned int total_used_memory;
extern unsigned int dma_memory_pointer;
extern unsigned int user_phys_memory;
extern unsigned int allocated_user_pages;
extern unsigned int allocated_page_tables;

void init_heap();
void* malloc(unsigned int size);
void free(void* ptr);
void* api_get_shared_memory(void);
void get_heap_map(char* buffer);

void* alloc_page_table(void);
void free_page_table(void* pt);
void* alloc_user_page(void);
void free_user_page(void* paddr);
unsigned int* create_task_page_dir(void);
void destroy_task_page_dir(unsigned int* pd);

#endif