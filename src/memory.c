#include "memory.h"
#include "vga.h"

#define BLOCK_SIZE 4096
#define TOTAL_BLOCKS 32768
#define BITMAP_SIZE (TOTAL_BLOCKS / 32)

unsigned int memory_bitmap[BITMAP_SIZE] = {0};

void bitmap_set(int bit) { memory_bitmap[bit / 32] |= (1 << (bit % 32)); }
void bitmap_clear(int bit) { memory_bitmap[bit / 32] &= ~(1 << (bit % 32)); }

int pmm_find_first_free_block() {
    for (int i = 0; i < BITMAP_SIZE; i++) {
        if (memory_bitmap[i] != 0xFFFFFFFF) {
            for (int bit = 0; bit < 32; bit++) {
                if (!(memory_bitmap[i] & (1 << bit))) return (i * 32) + bit;
            }
        }
    }
    return -1;
}

void* pmm_alloc_block() {
    int free_block = pmm_find_first_free_block();
    if (free_block == -1) { print_string("PANIK: OOM!\n"); return 0; }
    bitmap_set(free_block);
    return (void*)(free_block * BLOCK_SIZE);
}

void pmm_free_block(void* physical_address) {
    bitmap_clear((unsigned int)physical_address / BLOCK_SIZE);
}

// ============================================================================
// SAYFALAMA (PAGING) TABLOLARI VE İZOLASYON MİMARİSİ
// ============================================================================
unsigned int page_directory[1024] __attribute__((aligned(4096)));
unsigned int first_page_table[1024] __attribute__((aligned(4096))); // 0 - 4 MB
unsigned int heap_page_table[1024] __attribute__((aligned(4096)));  // 8 - 12 MB
unsigned int dma_page_table[1024] __attribute__((aligned(4096)));   // 12 - 16 MB

unsigned int vbe_page_tables[4][1024] __attribute__((aligned(4096)));
extern void enable_paging(unsigned int page_dir_address);

void init_paging(unsigned int framebuffer_addr) {
    for (int i = 0; i < 1024; i++) page_directory[i] = 0x00000002;
    
    // 1. Tablo (0 - 4 MB) -> Kernel, VGA ve BSS (Supervisor-only: | 3)
    for (unsigned int i = 0; i < 1024; i++) {
        first_page_table[i] = (i * 4096) | 3;
    }
    
    // PD[1] (4 - 8 MB) BİLEREK BOŞ BIRAKILDI!
    // Her uygulama kendi CR3 dizininde 0x400000-0x7FFFFF aralığını | 7 (User) olarak haritalar.
    
    // 3. Tablo (8 - 12 MB) -> Kernel Heap (Supervisor-only: | 3 — Ring-3 erişemez!)
    for (unsigned int i = 0; i < 1024; i++) {
        heap_page_table[i] = (0x800000 + (i * 4096)) | 3;
    }

    // 4. Tablo (12 - 16 MB):
    // - 0xC00000 - 0xDFFFFF (0..511): RTL8139 DMA ve Sayfa Tablosu Havuzu (Supervisor-only: | 3)
    // - 0xE00000 - 0xFFFFFF (512..1023): Shared GUI / IPC Alanı (User: | 7)
    for (unsigned int i = 0; i < 512; i++) {
        dma_page_table[i] = (0xC00000 + (i * 4096)) | 3;
    }
    for (unsigned int i = 512; i < 1024; i++) {
        dma_page_table[i] = (0xC00000 + (i * 4096)) | 7;
    }

    page_directory[0] = ((unsigned int)first_page_table) | 3; 
    // page_directory[1] BOŞ KALDI!
    page_directory[2] = ((unsigned int)heap_page_table) | 3; 
    page_directory[3] = ((unsigned int)dma_page_table) | 7;
    
    // Grafik Kartı Belleği (WM.ELF çizimi için | 7)
    if (framebuffer_addr != 0) {
        unsigned int pd_index = framebuffer_addr >> 22;
        if (pd_index > 3) { 
            for (int t = 0; t < 4; t++) { 
                unsigned int block_start = (pd_index + t) << 22; 
                for (int i = 0; i < 1024; i++) vbe_page_tables[t][i] = (block_start + (i * 4096)) | 7; 
                page_directory[pd_index + t] = ((unsigned int)vbe_page_tables[t]) | 7;
            }
        }
    }
    enable_paging((unsigned int)page_directory);
}

// IPC Toplantı Odasının Adresi
void* api_get_shared_memory(void) {
    return (void*)0xE00000; // 14. MB
}

// ============================================================================
// DMA (DOĞRUDAN BELLEK ERİŞİMİ) YÖNETİCİSİ - AĞ KARTI İÇİN (0xC00000 - 0xC7FFFF)
// ============================================================================
unsigned int dma_memory_pointer = 0xC00000;

void* dma_alloc(unsigned int size) {
    if (dma_memory_pointer + size >= 0x00C80000) {
        print_string("HATA: DMA bellek siniri asildi!\n");
        return 0;
    }
    void* ptr = (void*)dma_memory_pointer;
    dma_memory_pointer += size;
    if (dma_memory_pointer % 4 != 0) {
        dma_memory_pointer += (4 - (dma_memory_pointer % 4));
    }
    return ptr;
}

// ============================================================================
// DİNAMİK BELLEK YÖNETİCİSİ (HEAP / MALLOC / FREE)
// ============================================================================
#define HEAP_START 0x800000 // 8. MB
#define HEAP_SIZE  4194304  // 4 MB

struct block_header* heap_head;
struct block_header* next_fit_ptr;
unsigned int total_used_memory = 0;

void init_heap() {
    heap_head = (struct block_header*) HEAP_START;
    heap_head->size = HEAP_SIZE - sizeof(struct block_header);
    heap_head->is_free = 1;
    heap_head->next = 0; 
    next_fit_ptr = heap_head; 
    print_string("Dinamik Bellek (Heap) 8. MB adresine guvenle tasindi.\n");
}

void* malloc(unsigned int size) {
    if (size == 0) return 0;
    size = (size + 3) & ~3; 

    struct block_header* current = next_fit_ptr;
    struct block_header* start_search = current; 
    int wrapped = 0; 

    while (current != 0) {
        if (current->is_free && current->size >= size) {
            if (current->size > size + sizeof(struct block_header) + 4) {
                struct block_header* new_block = (struct block_header*)((unsigned int)current + sizeof(struct block_header) + size);
                new_block->size = current->size - size - sizeof(struct block_header);
                new_block->is_free = 1;
                new_block->next = current->next;
                
                current->size = size;
                current->next = new_block;
            }
            current->is_free = 0;
            
            next_fit_ptr = current->next;
            if (next_fit_ptr == 0) next_fit_ptr = heap_head;
            total_used_memory += current->size;
            return (void*)((unsigned int)current + sizeof(struct block_header));
        }
        current = current->next; 

        if (current == 0 && !wrapped) {
            current = heap_head;
            wrapped = 1;
        }
        if (wrapped && current == start_search) break;
    }
    print_string("HATA: Heap uzerinde yeterli bellek kalmadi!\n");
    return 0; 
}

void free(void* ptr) {
    if (ptr == 0) return;
    struct block_header* block = (struct block_header*)((unsigned int)ptr - sizeof(struct block_header));
    if (block->is_free) return;
    block->is_free = 1; 
    total_used_memory -= block->size;

    struct block_header* current = heap_head;
    while (current != 0 && current->next != 0) {
        if (current->is_free && current->next->is_free) {
            current->size += current->next->size + sizeof(struct block_header);
            current->next = current->next->next;
        } else {
            current = current->next; 
        }
    }
    next_fit_ptr = heap_head;
}

// ============================================================================
// SAYFA TABLOSU HAVUZU (0x00C80000 - 0x00DFFFFF : 384 Tablo = 1.5 MB)
// ============================================================================
#define PT_POOL_START   0x00C80000
#define PT_POOL_COUNT   384
#define PT_BITMAP_WORDS (PT_POOL_COUNT / 32)

unsigned int pt_pool_bitmap[PT_BITMAP_WORDS] = {0};
unsigned int allocated_page_tables = 0;

void* alloc_page_table(void) {
    for (unsigned int w = 0; w < PT_BITMAP_WORDS; w++) {
        if (pt_pool_bitmap[w] != 0xFFFFFFFF) {
            for (unsigned int bit = 0; bit < 32; bit++) {
                if (!(pt_pool_bitmap[w] & (1U << bit))) {
                    pt_pool_bitmap[w] |= (1U << bit);
                    allocated_page_tables++;
                    unsigned int idx = (w * 32) + bit;
                    unsigned int* pt = (unsigned int*)(PT_POOL_START + (idx * 4096));
                    for (int i = 0; i < 1024; i++) pt[i] = 0;
                    return (void*)pt;
                }
            }
        }
    }
    print_string("HATA: Sayfa tablosu havuzu doldu!\n");
    return 0;
}

void free_page_table(void* pt) {
    unsigned int addr = (unsigned int)pt;
    unsigned int pool_end = PT_POOL_START + (PT_POOL_COUNT * 4096);
    if (addr < PT_POOL_START || addr >= pool_end || (addr & 0xFFF) != 0) return;

    unsigned int idx = (addr - PT_POOL_START) / 4096;
    unsigned int w = idx / 32;
    unsigned int bit = idx % 32;
    if (pt_pool_bitmap[w] & (1U << bit)) {
        pt_pool_bitmap[w] &= ~(1U << bit);
        if (allocated_page_tables > 0) allocated_page_tables--;
    }
}

void* alloc_page_aligned(void) {
    return alloc_page_table();
}

// ============================================================================
// KULLANICI FİZİKSEL SAYFA HAVUZU (16 MB - 128 MB : 28.672 Sayfa = 112 MB)
// ============================================================================
#define USER_POOL_START   0x01000000
#define USER_PAGE_COUNT   28672
#define USER_BITMAP_WORDS (USER_PAGE_COUNT / 32)

unsigned int user_page_bitmap[USER_BITMAP_WORDS] = {0};
unsigned int allocated_user_pages = 0;
unsigned int user_phys_memory = USER_POOL_START;

void* alloc_user_page(void) {
    for (unsigned int w = 0; w < USER_BITMAP_WORDS; w++) {
        if (user_page_bitmap[w] != 0xFFFFFFFF) {
            for (unsigned int bit = 0; bit < 32; bit++) {
                if (!(user_page_bitmap[w] & (1U << bit))) {
                    user_page_bitmap[w] |= (1U << bit);
                    allocated_user_pages++;
                    unsigned int idx = (w * 32) + bit;
                    unsigned int addr = USER_POOL_START + (idx * 4096);
                    if (addr + 4096 > user_phys_memory) {
                        user_phys_memory = addr + 4096;
                    }
                    return (void*)addr;
                }
            }
        }
    }
    print_string("HATA: Kullanici fiziksel bellek havuzu (16-128 MB) doldu!\n");
    return 0;
}

void free_user_page(void* paddr) {
    unsigned int addr = (unsigned int)paddr;
    unsigned int pool_end = USER_POOL_START + (USER_PAGE_COUNT * 4096);
    if (addr < USER_POOL_START || addr >= pool_end || (addr & 0xFFF) != 0) return;

    unsigned int idx = (addr - USER_POOL_START) / 4096;
    unsigned int w = idx / 32;
    unsigned int bit = idx % 32;
    if (user_page_bitmap[w] & (1U << bit)) {
        user_page_bitmap[w] &= ~(1U << bit);
        if (allocated_user_pages > 0) allocated_user_pages--;
    }
}

// ============================================================================
// GÖREV SAYFA DİZİNLERİ (32 YUVA - YENİDEN KULLANILABİLİR)
// ============================================================================
#define MAX_USER_PDIRS 32
extern unsigned int page_directory[1024];

unsigned int task_page_dirs[MAX_USER_PDIRS][1024] __attribute__((aligned(4096)));
unsigned char task_pd_used[MAX_USER_PDIRS] = {0};

unsigned int* create_task_page_dir(void) {
    for (int slot = 0; slot < MAX_USER_PDIRS; slot++) {
        if (!task_pd_used[slot]) {
            task_pd_used[slot] = 1;
            unsigned int* pd = task_page_dirs[slot];
            for (int i = 0; i < 1024; i++) {
                pd[i] = page_directory[i];
            }
            return pd;
        }
    }
    print_string("UYARI: Tum sayfa dizini yuvalari (32/32) dolu!\n");
    return (unsigned int*)page_directory;
}

void destroy_task_page_dir(unsigned int* pd) {
    if (pd == 0 || pd == page_directory) return;

    for (int pdindex = 0; pdindex < 1024; pdindex++) {
        if ((pd[pdindex] & 1) && (pd[pdindex] != page_directory[pdindex])) {
            unsigned int* pt = (unsigned int*)(pd[pdindex] & 0xFFFFF000);
            for (int ptindex = 0; ptindex < 1024; ptindex++) {
                if (pt[ptindex] & 1) {
                    unsigned int paddr = pt[ptindex] & 0xFFFFF000;
                    free_user_page((void*)paddr);
                }
            }
            free_page_table(pt);
        }
        pd[pdindex] = 0;
    }

    for (int slot = 0; slot < MAX_USER_PDIRS; slot++) {
        if (task_page_dirs[slot] == pd) {
            task_pd_used[slot] = 0;
            break;
        }
    }
}

// ============================================================================
// PAYLAŞILAN KÜTÜPHANE (SHARED OBJECT) HARİTALAMA MOTORU
// ============================================================================
extern void map_vaddr_to_paddr(unsigned int* page_dir, unsigned int vaddr, unsigned int paddr);

void map_shared_library(unsigned int* page_dir, unsigned int vaddr, unsigned int paddr, unsigned int size) {
    unsigned int start_page = vaddr & 0xFFFFF000;
    unsigned int end_page = (vaddr + size + 4095) & 0xFFFFF000;
    unsigned int current_paddr = paddr & 0xFFFFF000;
    
    for (unsigned int cur_v = start_page; cur_v < end_page; cur_v += 4096) {
        map_vaddr_to_paddr(page_dir, cur_v, current_paddr);
        current_paddr += 4096;
    }
}

// ============================================================================
// KERNEL HEAP BLOK HARİTASI DENETÇİSİ (MEMMAP İÇİN)
// ============================================================================
static void heap_append_hex(char* dest, unsigned int val) {
    const char hex_chars[] = "0123456789ABCDEF";
    int len = 0;
    while (dest[len] != '\0') len++;
    dest[len++] = '0';
    dest[len++] = 'x';
    for (int i = 28; i >= 0; i -= 4) {
        dest[len++] = hex_chars[(val >> i) & 0x0F];
    }
    dest[len] = '\0';
}

static void heap_append_uint(char* dest, unsigned int val) {
    char tmp[16];
    int i = 0;
    if (val == 0) tmp[i++] = '0';
    while (val > 0) {
        tmp[i++] = '0' + (val % 10);
        val /= 10;
    }
    int len = 0;
    while (dest[len] != '\0') len++;
    while (i > 0) dest[len++] = tmp[--i];
    dest[len] = '\0';
}

static void heap_append_str(char* dest, const char* src) {
    int len = 0;
    while (dest[len] != '\0') len++;
    int j = 0;
    while (src[j] != '\0') dest[len++] = src[j++];
    dest[len] = '\0';
}

void get_heap_map(char* buffer) {
    struct block_header* curr = heap_head;
    int idx = 0;
    while (curr != 0 && idx < 24) {
        unsigned int data_start = (unsigned int)curr + sizeof(struct block_header);
        unsigned int data_end = data_start + curr->size;

        heap_append_str(buffer, "[");
        heap_append_hex(buffer, data_start);
        heap_append_str(buffer, "-");
        heap_append_hex(buffer, data_end);
        heap_append_str(buffer, "] ");
        heap_append_uint(buffer, curr->size);
        heap_append_str(buffer, curr->is_free ? "B BOS\n" : "B DOLU\n");

        curr = curr->next;
        idx++;
    }
}