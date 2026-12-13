#ifndef TASK_H
#define TASK_H
// ELF Ana Başlık Yapısı
typedef struct {
    unsigned char e_ident[16];
    unsigned short e_type;
    unsigned short e_machine;
    unsigned int e_version;
    unsigned int e_entry;
    unsigned int e_phoff;
    unsigned int e_shoff;
    unsigned int e_flags;
    unsigned short e_ehsize;
    unsigned short e_phentsize;
    unsigned short e_phnum;
    unsigned short e_shentsize;
    unsigned short e_shnum;
    unsigned short e_shstrndx;
} elf32_ehdr_t;

// ELF Program Segment Başlığı (.text, .data vb.)
typedef struct {
    unsigned int p_type;
    unsigned int p_offset;
    unsigned int p_vaddr;
    unsigned int p_paddr;
    unsigned int p_filesz;
    unsigned int p_memsz;
    unsigned int p_flags;
    unsigned int p_align;
} elf32_phdr_t;
// YENİ: ELF Dinamik Bağlama (Shared Object) Yapıları
typedef struct {
    int d_tag;           // Bloğun Tipi (Örn: 1 = DT_NEEDED, 5 = DT_STRTAB)
    unsigned int d_val;  // Değer veya Adres
} elf32_dyn_t;

typedef struct {
    unsigned int st_name;
    unsigned int st_value;
    unsigned int st_size;
    unsigned char st_info;
    unsigned char st_other;
    unsigned short st_shndx;
} elf32_sym_t;

typedef struct {
    unsigned int r_offset;
    unsigned int r_info;
} elf32_rel_t;
// YENİ: VFS İçin Dosya Nesnesi (File Object)
typedef struct {
    int is_open;          // Dosya açık mı?
    int type;             // YENİ: 0 = Normal Disk Dosyası, 1 = Sanal Cihaz (Klavye vb.)
    unsigned int size;    // Dosyanın toplam boyutu
    unsigned int offset;  // Dosyanın neresinde kaldığımızı (imleç) tutar
    
    // Arka planda diske erişmek için gereken FAT16 bilgileri
    unsigned short cluster; 
    unsigned int lba_start;
    unsigned char target_ip[4];
    unsigned short target_port;
    unsigned short local_port;
} file_obj_t;

#define MAX_FD_PER_TASK 16 // Bir uygulama aynı anda en fazla 16 dosya açabilir
typedef struct task {
    unsigned int esp;
    unsigned int cr3;    
    unsigned int id;   
    unsigned int stack_base;    
    unsigned int app_base;     
    struct task* next;  
    int state;   
    unsigned int cpu_ticks; 
    unsigned int cpu_usage;
    unsigned int v_heap_end; 
    file_obj_t fd_table[MAX_FD_PER_TASK];
    
    unsigned int sleep_ticks;
    unsigned int user_stack_base;
    char name[24];               // Uygulama / görev adı
    unsigned int app_size;       // Ayrılan sabit uygulama RAM'i (65536 B)
    unsigned int elf_size;       // Diskteki gerçek ELF dosya boyutu
    unsigned int sbrk_bytes;     // sys_sbrk ile dinamik alınan ek fiziksel RAM
} task_t;

extern task_t* current_task;
void init_tasking(void);
int create_task(void (*func)(void), unsigned int app_base, char* args);
void yield(void);
void kill_task_by_id(int task_id);
void get_process_list(char* buffer);
void wake_task_by_id(int task_id);
void set_task_name(int task_id, const char* name, unsigned int elf_size, unsigned int app_size);
void get_memory_map(char* buffer);
extern task_t* ready_queue;
#endif