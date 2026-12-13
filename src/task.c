#include "task.h"
#include "memory.h" 
#include "string.h"
task_t* current_task;
task_t* ready_queue;
int next_pid = 1;
extern void set_kernel_stack(unsigned int stack);
// ELF motorunun varlığından derleyiciye önceden haber veriyoruz
unsigned int load_elf_segments(unsigned char* elf_data, unsigned int* page_dir, unsigned char* phys_base);
void map_vaddr_to_paddr(unsigned int* page_dir, unsigned int vaddr, unsigned int paddr);
void update_tss_esp0() {
    if (current_task != 0) {
        // YENİ: Kernel Stack alanı 8KB'ın en tepesine çekildi
        set_kernel_stack(current_task->stack_base + 8192);
    }
}
void init_tasking() {
    current_task = (task_t*)malloc(sizeof(task_t));
    current_task->id = 0;
    current_task->app_base = 0;
    
    current_task->cpu_ticks = 0; 
    current_task->cpu_usage = 0; 
    current_task->sleep_ticks = 0;
    // ==========================================
    // YENİ EKLENEN KISIM: KERNEL HAFIZA HARİTASI
    // ==========================================
    extern unsigned int page_directory[1024];
    current_task->cr3 = (unsigned int)page_directory; 
    // ==========================================

    current_task->next = current_task; 
    ready_queue = current_task;
    strcpy(current_task->name, "KERNEL");
    current_task->app_size = 0x400000;
    current_task->elf_size = 0;
    current_task->sbrk_bytes = 0;
}

#define USER_STACK_PAGES 4
#define USER_STACK_TOP   0x00800000
#define USER_STACK_BASE  (USER_STACK_TOP - (USER_STACK_PAGES * 4096)) // 0x007FC000

int create_task(void (*func)(void), unsigned int app_base, char* args) {
    task_t* new_task = (task_t*)malloc(sizeof(task_t));
    unsigned char* p = (unsigned char*)new_task;
    for (unsigned int i = 0; i < sizeof(task_t); i++) p[i] = 0;

    new_task->id = next_pid++;
    new_task->app_base = app_base; 
    new_task->cpu_ticks = 0;
    new_task->cpu_usage = 0;
    new_task->sleep_ticks = 0;
    new_task->state = 0;
    new_task->v_heap_end = 0x410000;

    int is_user = (app_base != 0);
    new_task->user_stack_base = is_user ? USER_STACK_BASE : 0;
    strcpy(new_task->name, is_user ? "APP.ELF" : "BG_TASK");
    new_task->app_size = is_user ? 65536 : 0;
    new_task->elf_size = 0;
    new_task->sbrk_bytes = 0;

    // Argümanı CR3 değişmeden önce güvenli bir çekirdek tamponuna al
    char k_args[256];
    int has_args = 0;
    int arg_len = 0;
    if (args != 0 && args[0] != '\0') {
        while (args[arg_len] != '\0' && arg_len < 255) {
            k_args[arg_len] = args[arg_len];
            arg_len++;
        }
        k_args[arg_len] = '\0';
        arg_len++; // '\0' dahil
        has_args = 1;
    }

    // Ring-0 Çekirdek Yığını (8 KB - Supervisor-only Heap içinde)
    unsigned int* stack = (unsigned int*)malloc(8192);
    new_task->stack_base = (unsigned int)stack;
    unsigned int stack_top_addr = (unsigned int)stack + 8192;

    extern unsigned int* create_task_page_dir(void);
    extern unsigned int page_directory[1024];

    if (is_user) {
        new_task->cr3 = (unsigned int)create_task_page_dir();
        unsigned int kernel_cr3;
        
        __asm__ __volatile__("cli"); 
        __asm__ __volatile__("mov %%cr3, %0" : "=r"(kernel_cr3) :: "memory"); 
        __asm__ __volatile__("mov %0, %%cr3" :: "r"(new_task->cr3) : "memory");

        unsigned int actual_entry_point = (unsigned int)func;
        unsigned int elf_entry = load_elf_segments((unsigned char*)func, (unsigned int*)new_task->cr3, (unsigned char*)app_base);
        if (elf_entry != 0) {
            actual_entry_point = elf_entry; 
        }

        // İzole 16 KB Ring-3 User Stack sayfalarını (0x007FC000 - 0x00800000) haritala
        for (unsigned int pg = 0; pg < USER_STACK_PAGES; pg++) {
            unsigned int u_paddr = (unsigned int)alloc_user_page();
            map_vaddr_to_paddr((unsigned int*)new_task->cr3, USER_STACK_BASE + (pg * 4096), u_paddr);
        }
        // Yeni haritalanan User Stack sayfaları için TLB tazele
        __asm__ __volatile__("mov %0, %%cr3" :: "r"(new_task->cr3) : "memory");

        unsigned int user_esp = USER_STACK_TOP;
        unsigned int user_args_ptr = 0;

        if (has_args) {
            user_esp -= arg_len;
            user_esp &= ~3;
            char* u_dst = (char*)user_esp;
            for (int i = 0; i < arg_len; i++) u_dst[i] = k_args[i];
            user_args_ptr = user_esp;
        }

        // Ring-3 _start(char* args) giriş çerçevesi
        user_esp -= 4;
        *((unsigned int*)user_esp) = user_args_ptr;
        user_esp -= 4;
        *((unsigned int*)user_esp) = 0x00000000;

        __asm__ __volatile__("mov %0, %%cr3" :: "r"(kernel_cr3) : "memory"); 
        __asm__ __volatile__("sti");

        unsigned int* stack_top = (unsigned int*)stack_top_addr;
        *(--stack_top) = 0x23;               // User SS
        *(--stack_top) = user_esp;           // User ESP (0x007FFxxx)
        *(--stack_top) = 0x202;              // EFLAGS (IF=1)
        *(--stack_top) = 0x1B;               // User CS
        *(--stack_top) = actual_entry_point; // EIP

        *(--stack_top) = 0; // EAX
        *(--stack_top) = 0; // ECX
        *(--stack_top) = 0; // EDX
        *(--stack_top) = 0; // EBX
        *(--stack_top) = 0; // ESP
        *(--stack_top) = 0; // EBP
        *(--stack_top) = 0; // ESI
        *(--stack_top) = 0; // EDI
        new_task->esp = (unsigned int)stack_top;
    } else {
        new_task->cr3 = (unsigned int)page_directory;
        char* target_args = 0;
        if (has_args) {
            stack_top_addr -= arg_len;
            stack_top_addr &= ~3;
            strcpy((char*)stack_top_addr, k_args);
            target_args = (char*)stack_top_addr;
        }

        unsigned int* stack_top = (unsigned int*)stack_top_addr;
        *(--stack_top) = (unsigned int)target_args;
        *(--stack_top) = 0x00000000;

        *(--stack_top) = 0x202;
        *(--stack_top) = 0x08;
        *(--stack_top) = (unsigned int)func;

        *(--stack_top) = 0; // EAX
        *(--stack_top) = 0; // ECX
        *(--stack_top) = 0; // EDX
        *(--stack_top) = 0; // EBX
        *(--stack_top) = 0; // ESP
        *(--stack_top) = 0; // EBP
        *(--stack_top) = 0; // ESI
        *(--stack_top) = 0; // EDI
        new_task->esp = (unsigned int)stack_top;
    }
    
    new_task->next = ready_queue->next;
    ready_queue->next = new_task;
    
    return new_task->id; 
}
// YENİ: Uyuyan bir görevi dışarıdan uyandırma servisi
void wake_task_by_id(int task_id) {
    if (ready_queue == 0) return;
    
    task_t* curr = ready_queue;
    do {
        if (curr->id == task_id) {
            curr->state = 0; // 0 = RUNNABLE (Uykudan uyandır)
            return;
        }
        curr = curr->next;
    } while (curr != ready_queue);
}
// ARTIK TASK_SWITCH YOK! Yield doğrudan donanım kesmesini tetikler.
void yield() {
    __asm__ __volatile__ ("int $129"); // Saati bozmayan yeni görev değiştiricimiz!
}

void kill_task_by_id(int task_id) {
    task_t* curr = ready_queue;
    if (curr == 0) return;
    do {
        if ((int)curr->next->id == task_id) { 
            task_t* target = curr->next;
            
            if (ready_queue == target) {
                ready_queue = target->next;
            }
            curr->next = target->next; 

            if (target->cr3 != 0) {
                destroy_task_page_dir((unsigned int*)target->cr3);
            }
            
            if (target->stack_base != 0) {
                free((void*)target->stack_base);
            }
            
            if (target->id >= 2 && target->app_base != 0) {
                unsigned int original_ptr = *((unsigned int*)(target->app_base - 4));
                free((void*)original_ptr);
            }
            
            free(target);
            return; 
        }
        curr = curr->next;
    } while (curr != ready_queue);
}

// =========================================================================
// 1. ZIRH: SANAL BELLEK YÖNLENDİRİCİSİ (Virtual to Physical Memory Mapper)
// =========================================================================
void map_vaddr_to_paddr(unsigned int* page_dir, unsigned int vaddr, unsigned int paddr) {
    unsigned int pdindex = vaddr >> 22;
    unsigned int ptindex = (vaddr >> 12) & 0x03FF;
    
    unsigned int* pt;
    if ((page_dir[pdindex] & 1) == 0) { // Page Table (Sayfa Tablosu) yoksa yarat
        
        // KUSURSUZ ZIRH: Malloc kullanılamaz çünkü MMU 4096 katları ister!
        extern void* alloc_page_aligned(void);
        pt = (unsigned int*)alloc_page_aligned();
        
        for(int i = 0; i < 1024; i++) pt[i] = 0;
        page_dir[pdindex] = ((unsigned int)pt) | 7; // Present, R/W, User
    } else {
        pt = (unsigned int*)(page_dir[pdindex] & 0xFFFFF000);
    }
    pt[ptindex] = (paddr & 0xFFFFF000) | 7; // Present, R/W, User
}

// =========================================================================
// KUSURSUZ AKILLI ELF YÜKLEYİCİ & DYNAMIC LINKER (.SO DESTEĞİ)
// =========================================================================

// Global Hafıza: Ortak kütüphane fiziksel RAM'de sadece 1 kez tutulacak!
unsigned char* shared_libc_phys = 0;
unsigned int shared_libc_size = 0;

unsigned int load_elf_segments(unsigned char* elf_data, unsigned int* page_dir, unsigned char* phys_base) {
    elf32_ehdr_t* header = (elf32_ehdr_t*)elf_data;
    if (header->e_ident[0] != 0x7F) return 0; 
    
    unsigned int strtab_offset = 0;
    
    elf32_phdr_t* phdr = (elf32_phdr_t*)(elf_data + header->e_phoff);
    for (int i = 0; i < header->e_phnum; i++) {
        if (phdr[i].p_type == 1) { // 1 = PT_LOAD (Normal Kod/Veri Segmenti)
            unsigned int vaddr = phdr[i].p_vaddr;
            unsigned int memsz = phdr[i].p_memsz;
            unsigned int filesz = phdr[i].p_filesz;
            unsigned int offset = phdr[i].p_offset;
            
            unsigned char* dest = phys_base + (vaddr & 0xFFF);
            unsigned char* src = elf_data + offset;
            for (unsigned int j = 0; j < filesz; j++) dest[j] = src[j];
            for (unsigned int j = filesz; j < memsz; j++) dest[j] = 0;
            
            unsigned int page_start = vaddr & 0xFFFFF000;
            unsigned int page_end = (vaddr + memsz + 4095) & 0xFFFFF000;
            for (unsigned int cur_v = page_start; cur_v < page_end; cur_v += 4096) {
                unsigned int diff = cur_v - page_start;
                unsigned int paddr = (unsigned int)phys_base + diff;
                extern void map_vaddr_to_paddr(unsigned int*, unsigned int, unsigned int);
                map_vaddr_to_paddr(page_dir, cur_v, paddr);
            }
        }
        else if (phdr[i].p_type == 2) { // 2 = PT_DYNAMIC (Ortak Kütüphane İsteği)
            elf32_dyn_t* dyn_table = (elf32_dyn_t*)(elf_data + phdr[i].p_offset);
            
            int d = 0;
            while (dyn_table[d].d_tag != 0) { // DT_NEEDED tespiti
                if (dyn_table[d].d_tag == 1) { 
                    extern void terminal_print(const char*);
                    terminal_print("[ KERNEL ] Uygulama ortak kutuphane (LIBC.SO) talep etti.");
                    
                    // 1. ADIM: Kütüphane RAM'de yoksa, DİSKTEN SADECE 1 KEZ OKU!
                    if (shared_libc_phys == 0) {
                        terminal_print("[ KERNEL ] LIBC.SO ilk kez yukleniyor... Fiziksel RAM'e aliniyor.");
                        extern void* malloc(unsigned int);
                        // Kütüphane için 64KB yer ayır ve Sayfa (4096) hizalaması yap
                        unsigned char* raw_mem = (unsigned char*)malloc(65536 + 4096);
                        shared_libc_phys = (unsigned char*)(((unsigned int)raw_mem + 4095) & 0xFFFFF000);
                        
                        extern int ardaos_read_file(const char*, const char*, unsigned char*);
                        int sz = ardaos_read_file("LIBC", "SO", shared_libc_phys);
                        
                        if (sz > 0) {
                            shared_libc_size = sz;
                        } else {
                            terminal_print("[ HATA ] LIBC.SO diskte bulunamadi!");
                        }
                    }
                    
                    // 2. ADIM: Kütüphane RAM'deyse, UYGULAMANIN SANAL BELLEĞİNE (0x60000000) BAĞLA!
                    if (shared_libc_size > 0) {
                        extern void map_shared_library(unsigned int*, unsigned int, unsigned int, unsigned int);
                        // Hangi uygulama açılırsa açılsın, LIBC.SO her zaman 0x60000000 adresindemiş gibi davranacak!
                        map_shared_library(page_dir, 0x60000000, (unsigned int)shared_libc_phys, shared_libc_size);
                        terminal_print("[ KERNEL ] MMU Illuzyonu basarili: LIBC.SO sanal bellege kopyalanmadan baglandi!");
                    }
                }
                d++;
            }
        }
    }
    return header->e_entry; 
}

static void task_append_hex(char* dest, unsigned int val) {
    const char hex_chars[] = "0123456789ABCDEF";
    int len = strlen(dest);
    dest[len++] = '0';
    dest[len++] = 'x';
    for (int i = 28; i >= 0; i -= 4) {
        dest[len++] = hex_chars[(val >> i) & 0x0F];
    }
    dest[len] = '\0';
}

void set_task_name(int task_id, const char* name, unsigned int elf_size, unsigned int app_size) {
    if (ready_queue == 0 || name == 0) return;
    task_t* curr = ready_queue;
    do {
        if ((int)curr->id == task_id) {
            int last_slash = -1;
            for (int i = 0; name[i] != '\0'; i++) {
                if (name[i] == '/' || name[i] == '\\') last_slash = i;
            }
            const char* base = &name[last_slash + 1];
            int k = 0;
            while (base[k] != '\0' && k < 23) {
                char c = base[k];
                if (c >= 'a' && c <= 'z') c -= 32;
                curr->name[k++] = c;
            }
            curr->name[k] = '\0';
            curr->elf_size = elf_size;
            curr->app_size = app_size;
            return;
        }
        curr = curr->next;
    } while (curr != ready_queue);
}

void get_process_list(char* buffer) {
    strcpy(buffer, "PID | GOREV        | RAM ARALIGI\n");
    strcat(buffer, "---------------------------------------------\n");
    
    if (ready_queue == 0) {
        strcat(buffer, "Calisan gorev yok.\n");
        return;
    }
    
    task_t* curr = ready_queue;
    do {
        char num[16];
        itoa(curr->id, num);
        strcat(buffer, " ");
        strcat(buffer, num);
        if (curr->id < 10) strcat(buffer, "  | ");
        else strcat(buffer, " | ");

        strcat(buffer, curr->name);
        int nlen = strlen(curr->name);
        while (nlen < 12) { strcat(buffer, " "); nlen++; }
        strcat(buffer, " | ");

        if (curr->id == 0) {
            strcat(buffer, "0x00000000-0x003FFFFF\n");
        } else if (curr->app_base == 0) {
            task_append_hex(buffer, curr->stack_base);
            strcat(buffer, " (8KB)\n");
        } else {
            task_append_hex(buffer, curr->app_base);
            strcat(buffer, "-");
            task_append_hex(buffer, curr->app_base + curr->app_size);
            strcat(buffer, "\n");
        }
        curr = curr->next;
    } while (curr != ready_queue);
}

void get_memory_map(char* buffer) {
    char num[16];
    strcpy(buffer, "=== ARDAOS CANLI BELLEK HARITASI ===\n");

    strcat(buffer, "Kernel   : 0x00000000 - 0x003FFFFF (4096 KB)\n");

    strcat(buffer, "K-Heap   : 0x00800000 - 0x00BFFFFF (");
    itoa(total_used_memory / 1024, num);
    strcat(buffer, num);
    strcat(buffer, "/4096 KB)\n");

    strcat(buffer, "DMA/MMU  : 0x00C00000 - ");
    task_append_hex(buffer, dma_memory_pointer);
    strcat(buffer, " (");
    itoa((dma_memory_pointer - 0xC00000) / 1024, num);
    strcat(buffer, num);
    strcat(buffer, " KB)\n");

    strcat(buffer, "UserPool : 0x01000000 - ");
    task_append_hex(buffer, user_phys_memory);
    strcat(buffer, " (");
    itoa((user_phys_memory - 0x1000000) / 1024, num);
    strcat(buffer, num);
    strcat(buffer, " KB)\n");

    strcat(buffer, "--- GOREVLER ---\n");
    if (ready_queue != 0) {
        task_t* curr = ready_queue;
        do {
            strcat(buffer, "PID ");
            itoa(curr->id, num);
            strcat(buffer, num);
            strcat(buffer, " | ");
            strcat(buffer, curr->name);
            if (curr->elf_size > 0) {
                strcat(buffer, " (ELF: ");
                itoa(curr->elf_size, num);
                strcat(buffer, num);
                strcat(buffer, " B)");
            }
            strcat(buffer, "\n");

            if (curr->id == 0) {
                strcat(buffer, "  Kod/Veri: 0x00000000 - 0x003FFFFF (4096 KB)\n");
            } else if (curr->app_base != 0) {
                strcat(buffer, "  Kod/Veri: ");
                task_append_hex(buffer, curr->app_base);
                strcat(buffer, " - ");
                task_append_hex(buffer, curr->app_base + curr->app_size);
                strcat(buffer, " (64 KB)\n");
            }

            if (curr->user_stack_base != 0) {
                strcat(buffer, "  U-Stack : ");
                task_append_hex(buffer, curr->user_stack_base);
                strcat(buffer, " - 0x00800000 (16 KB)\n");
            }

            if (curr->stack_base != 0) {
                strcat(buffer, "  K-Stack : ");
                task_append_hex(buffer, curr->stack_base);
                strcat(buffer, " - ");
                task_append_hex(buffer, curr->stack_base + 8192);
                strcat(buffer, " (8 KB)\n");
            }

            if (curr->sbrk_bytes > 0) {
                strcat(buffer, "  Dinamik : +");
                itoa(curr->sbrk_bytes / 1024, num);
                strcat(buffer, num);
                strcat(buffer, " KB (Sanal: 0x00410000-");
                task_append_hex(buffer, curr->v_heap_end);
                strcat(buffer, ")\n");
            }

            curr = curr->next;
        } while (curr != ready_queue);
    }

    strcat(buffer, "--- KERNEL HEAP BLOKLARI ---\n");
    get_heap_map(buffer);
}

// =========================================================================
// 3. ZIRH: DİNAMİK UYGULAMA BELLEĞİ (sbrk - User Space Heap Genişletici)
// =========================================================================
unsigned int sys_sbrk(int increment) {
    
    unsigned int old_break = current_task->v_heap_end;
    if (increment == 0) return old_break;
    
    unsigned int new_break = old_break + increment;
    if (new_break >= 0x007F0000) return old_break;
    
    // Eğer istenilen bellek mevcut sayfa sınırını aşıyorsa yeni sayfalar haritala
    unsigned int start_page = (old_break + 4095) & 0xFFFFF000;
    unsigned int end_page = (new_break + 4095) & 0xFFFFF000;
    
    if (new_break > old_break) { 
        for (unsigned int vaddr = start_page; vaddr < end_page; vaddr += 4096) {
            unsigned int paddr = (unsigned int)alloc_user_page();
            if (paddr == 0) return old_break;
            map_vaddr_to_paddr((unsigned int*)current_task->cr3, vaddr, paddr);
        }
        __asm__ __volatile__("mov %0, %%cr3" : : "r"(current_task->cr3));
    }
    
    current_task->v_heap_end = new_break;
    return old_break; // Uygulamaya kullanabileceği güvenli başlangıç adresini döndür
}
// YENİ: Görevi belirtilen milisaniye kadar dondurur
void sleep_task(unsigned int ms) {
    if (current_task == 0) return;
    // PIT frekansımız 100 Hz (Saniyede 100 vuruş). Her tick = 10 ms.
    unsigned int ticks = ms / 10;
    if (ticks == 0) ticks = 1; // En az 1 tick (10ms) uyu

    current_task->sleep_ticks = ticks;
    current_task->state = 1; // DURUM: 1 (BLOCKED / UYKUDA)
    yield(); // İşlemciyi anında sıradaki göreve devret!
}
