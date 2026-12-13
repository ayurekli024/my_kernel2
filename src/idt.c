#include "idt.h"
#include "io.h"
#include "graphics.h" // En üste eklemeyi unutma!
#include "task.h"
#include "../sdk/ardaos.h" 
struct IDT_entry {
    unsigned short offset_lowerbits; unsigned short selector;
    unsigned char zero; unsigned char type_attr; unsigned short offset_higherbits;
} __attribute__((packed));

struct IDT_pointer { unsigned short limit; unsigned int base; } __attribute__((packed));

struct IDT_entry idt[256];
struct IDT_pointer idt_ptr;

void idt_set_gate(unsigned char num, unsigned long base, unsigned short sel, unsigned char flags) {
    idt[num].offset_lowerbits = base & 0xFFFF;
    idt[num].offset_higherbits = (base >> 16) & 0xFFFF;
    idt[num].selector = sel; idt[num].zero = 0; idt[num].type_attr = flags;
}

void pic_remap(void) {
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02);
    outb(0x21, 0x01); outb(0xA1, 0x01);
    
    // --- GERÇEK DONANIMSAL İZOLASYON ---
    
    // MASTER PIC: Klavye (Bit 1), Slave (Bit 2) ve YENİ: Ses Kartı IRQ5 (Bit 5) AÇIK
    // İkili: 11011001 = 0xD9
    outb(0x21, 0xD9);
    
    // SLAVE PIC: Fare (Bit 4) ve Ağ Kartı IRQ11 (Bit 3) AÇIK 
    // İkili: 11100111 = 0xE7
    outb(0xA1, 0xE7);
}
// ... (Üst kısımdaki pic_remap ve struct tanımları aynı kalacak) ...
extern void api_add_shape(int x, int y, int w, int h, unsigned int color);
extern char last_game_key;
extern void api_clear_shapes(void);
extern int api_create_window(const char* title, int w, int h);
extern int api_get_key(void);
extern int api_write_file(const char*, const char*, unsigned char*);
extern int api_read_file(const char*, const char*, unsigned char*);
extern void api_exit_app(void);
// Yeni Eklenen Dış Bağlantılar
extern void isr_default_ex(void);
extern void isr_default_int(void);
extern void isr0(void);
extern void isr8(void);
extern void isr13(void);
extern void isr14(void);
extern void keyboard_handler(void);
extern void mouse_handler(void);
extern void timer_handler(void);
extern void syscall_handler(void);
extern void yield_handler(void);

extern task_t* current_task;
extern int task_to_kill;
extern void terminal_print(const char* text);
extern void yield(void);
extern gui_state_t* gui;
// Mavi Ekran (BSOD) Motoru
void fault_handler(int int_no, int err_code) {
    (void)err_code;
    // ========================================================
    // YENİ: ZEKİ CELLAT (RING 3 KORUMASI)
    // ========================================================
    // Eğer çöken görev Kernel (0) veya System (1) değilse (Yani harici bir uygulamaysa)
    if (current_task != 0 && current_task->id >= 2) {
        
        if (int_no == 14) {
            terminal_print("[ GUVENLIK ] Engellendi! Uygulama Kernel'e saldirdi (Page Fault).");
            
            // Çökmeye sebep olan geçersiz bellek adresini (CR2) işlemciden al
            unsigned int cr2_addr;
            __asm__ __volatile__ ("mov %%cr2, %0" : "=r" (cr2_addr));
            
            // Adresi Hex (0x...) formatında ekrana bas
            char hex_str[64] = "[ HATA DETAYI ] Adres: 0x";
            char hex_chars[] = "0123456789ABCDEF";
            int idx = 25;
            for (int i = 28; i >= 0; i -= 4) {
                hex_str[idx++] = hex_chars[(cr2_addr >> i) & 0x0F];
            }
            hex_str[idx] = '\0';
            terminal_print(hex_str);
        }
        else if (int_no == 13) terminal_print("[ GUVENLIK ] Engellendi! Yetkisiz donanim erisimi (GPF).");
        else terminal_print("[ GUVENLIK ] Uygulama kural ihlali yapti ve sonlandirildi!");

        // Görevi ana döngüdeki Cellat motoruna devret (Penceresi ve RAM'i silinecek)
        task_to_kill = current_task->id; 
        current_task->state = 1; 
        
        // Kazayla dönerse diye işlemciyi yormayan sonsuz bir karantina döngüsü
        while(1) {
            yield(); 
        }
        return; // İşlemci asla buraya ulaşmaz ama C dili kuralları gereği koyuyoruz
    }
    extern void reset_clipping_rect(void);
    extern void mark_screen_dirty(void);
    reset_clipping_rect();
    mark_screen_dirty();
    draw_rect(0, 0, 1024, 768, 0x000000AA);
    draw_string(50, 50, "FATAL ERROR: KERNEL PANIC", 0x00FFFFFF, 0x000000AA);
    draw_string(50, 80, "Isletim sisteminiz kritik bir hatayla karsilasti ve durduruldu.", 0x00FFFFFF, 0x000000AA);

    if (int_no == 0) {
        draw_string(50, 110, "HATA KODU: 0 (Divide by Zero)", 0x00FFFFFF, 0x000000AA);
    } else if (int_no == 6) {
        draw_string(50, 110, "HATA KODU: 6 (Invalid Opcode - Gecersiz CPU Komutu)", 0x00FFFFFF, 0x000000AA);
    } else if (int_no == 8) {
        draw_string(50, 110, "HATA KODU: 8 (Double Fault - Cifte Hata!)", 0x00FFFFFF, 0x000000AA);
    } else if (int_no == 11) {
        draw_string(50, 110, "HATA KODU: 11 (Segment Not Present)", 0x00FFFFFF, 0x000000AA);
    } else if (int_no == 13) {
        draw_string(50, 110, "HATA KODU: 13 (General Protection Fault)", 0x00FFFFFF, 0x000000AA);
    } else if (int_no == 14) {
        draw_string(50, 110, "HATA KODU: 14 (Page Fault - Gecersiz Bellek Erisimi)", 0x00FFFFFF, 0x000000AA);
    } else if (int_no == 255) {
        draw_string(50, 110, "HATA KODU: Yakalanmamis Bir CPU Istisnasi Olustu!", 0x00FFFFFF, 0x000000AA);
    } else {
        draw_string(50, 110, "HATA KODU: Bilinmeyen Istisna", 0x00FFFFFF, 0x000000AA);
    }

    draw_string(50, 150, "Lutfen sisteminizi fiziksel olarak yeniden baslatin.", 0x00FFFFFF, 0x000000AA);

    // YENİ: Mavi ekranı RAM'den çıkarıp gerçek monitöre itiyoruz!
    extern void swap_buffers(void);
    swap_buffers();

    while(1) {
        __asm__ __volatile__ ("cli; hlt");
    }
}

void init_idt(void) {
    idt_ptr.limit = (sizeof(struct IDT_entry) * 256) - 1;
    idt_ptr.base = (unsigned int)&idt;
    
    // 1. ZIRH: İlk 32 Kapı CPU Hatalarıdır! (Doğrudan Mavi Ekrana gider)
    for(int i = 0; i < 32; i++) {
        idt_set_gate(i, (unsigned long)isr_default_ex, 0x08, 0x8E);
    }
    
    // 2. ZIRH: 32-255 Arası Donanım Kesmeleridir! (Çökmeyi engeller, yola devam eder)
    for(int i = 32; i < 256; i++) {
        idt_set_gate(i, (unsigned long)isr_default_int, 0x08, 0x8E);
    }
    
    // Kendi yazdığımız özel hata yakalayıcıları üzerine zımbalıyoruz
    // 2. ADIM: Kendi kapılarımızı (üzerine yazarak) sisteme tanıtıyoruz
    idt_set_gate(0, (unsigned long)isr0, 0x08, 0x8E);
    idt_set_gate(8, (unsigned long)isr8, 0x08, 0x8E);   // YENİ: Sessiz kilitlenmeyi çözen kapı!
    idt_set_gate(13, (unsigned long)isr13, 0x08, 0x8E);
    idt_set_gate(14, (unsigned long)isr14, 0x08, 0x8E);
    idt_set_gate(32, (unsigned long)timer_handler, 0x08, 0x8E);
    // Kendi yazdığımız donanım sürücüleri
    idt_set_gate(33, (unsigned long)keyboard_handler, 0x08, 0x8E);
    // YENİ: Sound Blaster 16 (SB16) için IRQ 5 (INT 37) Kapısı
    extern void sb16_handler(void);
    idt_set_gate(37, (unsigned long)sb16_handler, 0x08, 0x8E);
    idt_set_gate(44, (unsigned long)mouse_handler, 0x08, 0x8E);
    // YENİ: Ağ Kartı (RTL8139) için IRQ 11 (INT 43) Kapısı
    extern void rtl8139_handler(void);
    idt_set_gate(43, (unsigned long)rtl8139_handler, 0x08, 0x8E);
    // YENİ: DPL 3 (0xEE) ile bu kesmeleri Ring 3 (Kullanıcı) moduna açıyoruz!
    idt_set_gate(128, (unsigned long)syscall_handler, 0x08, 0xEE); 
    idt_set_gate(129, (unsigned long)yield_handler, 0x08, 0xEE);
    __asm__ __volatile__ ("lidt %0" : : "m" (idt_ptr));
}
// ==========================================
// ARDAOS API MERKEZİ (SYSCALL ROUTER)
// ==========================================
int syscall_handler_main(unsigned int sys_num, unsigned int arg1, unsigned int arg2, unsigned int arg3, unsigned int arg4, unsigned int arg5) {
    // API No 1: Nokta Çiz (put_pixel)
    // Beklenen: arg1=x, arg2=y, arg3=color
    if (sys_num == 1) {
        put_pixel(arg1, arg2, arg3);
        return 1; // Başarılı
    }
    
    // API No 2: Dikdörtgen/Pencere Çiz (draw_rect)
    // Beklenen: arg1=x, arg2=y, arg3=w, arg4=h, arg5=color
    else if (sys_num == 2) {
        draw_rect(arg1, arg2, arg3, arg4, arg5);
        return 1; 
    }
    
    // API No 3: Ekrana Yazı Yaz (draw_string)
    // Beklenen: arg1=x, arg2=y, arg3=metin_adresi, arg4=fg_color, arg5=bg_color
    else if (sys_num == 3) {
        draw_string(arg1, arg2, (const char*)arg3, arg4, arg5);
        return 1;
    }
    else if (sys_num == 4) {
        yield();
        return 1;
    }
    
    // API No 5: Masaüstüne Kalıcı Şekil Ekle (Ekran silinse bile kalır)
    else if (sys_num == 5) {
        api_add_shape(arg1, arg2, arg3, arg4, arg5);
        return 1;
    }
     
    else if (sys_num == 6) {
        return api_get_key();
    }
    else if (sys_num == 7) {
        api_clear_shapes();
        return 1;
    }
    // API No 8: Harici Uygulamalar İçin Dinamik Pencere Oluşturucu
    else if (sys_num == 8) {
        return api_create_window((const char*)arg1, arg2, arg3);
    }
    // YENİ - API No 9: Manuel Çıkış ve RAM İadesi (sys_exit)
    // API No 9: Manuel Çıkış ve Zombi İşaretleme (sys_exit)
    else if (sys_num == 9) {
        extern void api_exit_app(void);
        api_exit_app(); // Çekirdeğe git ve CPU'yu devret
        return 1;
    }
    // API No 10: Dosya Yazma (Şimdilik eski haliyle kalacak, ileride VFS'e geçecek)
    else if (sys_num == 10) {
        return api_write_file((const char*)arg1, (const char*)arg2, (unsigned char*)arg3);
    }
    
    // ==========================================
    // YENİ VFS (Sanal Dosya Sistemi) Syscalls
    // ==========================================
    
    // API No 11: sys_open (Dosyayı aç ve FD dön)
    // Beklenen: arg1=name, arg2=ext
    else if (sys_num == 11) {
        unsigned int base = current_task->app_base;
        const char* real_name = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        const char* real_ext = (unsigned int)arg2 < 0x100000 ? (const char*)(base + arg2) : (const char*)arg2;
        extern int vfs_open(const char*, const char*);
        return vfs_open(real_name, real_ext);
    }
    // API No 12: Terminale Mesaj Yazdirma (sys_print)
    else if (sys_num == 12) {
        extern void api_print(const char*);
        api_print((const char*)arg1);
        return 1;
    }
    // API No 13: Asenkron Tuş Okuma (Oyunlar için)
    else if (sys_num == 13) {
        extern int api_poll_key(void);
        return api_poll_key();
    }
    // YENİ - API No 14: Paylaşılan Bellek (Shared Memory) İsteği
    else if (sys_num == 14) {
        extern void* api_get_shared_memory(void);
        return (unsigned int)api_get_shared_memory();
    }
    // API No 15: sys_read (FD kullanarak oku)
    // Beklenen: arg1=fd, arg2=buffer, arg3=count
    else if (sys_num == 15) {
        unsigned int base = current_task->app_base;
        unsigned char* real_buffer = (unsigned int)arg2 < 0x100000 ? (unsigned char*)(base + arg2) : (unsigned char*)arg2;
        extern int vfs_read(int, unsigned char*, int);
        return vfs_read((int)arg1, real_buffer, (int)arg3);
    }
    
    // API No 16: sys_close (Dosyayı kapat)
    // Beklenen: arg1=fd
    else if (sys_num == 16) {
        extern void vfs_close(int);
        vfs_close((int)arg1);
        return 1;
    }
    // API No 17: sys_write (FD kullanarak yaz)
    else if (sys_num == 17) {
        unsigned int base = current_task->app_base;
        unsigned char* real_buffer = (unsigned int)arg2 < 0x100000 ? (unsigned char*)(base + arg2) : (unsigned char*)arg2;
        extern int vfs_write(int, unsigned char*, int);
        return vfs_write((int)arg1, real_buffer, (int)arg3);
    }
    // API No 18: sys_get_app_base (Uygulamanın RAM'deki gerçek adresini dön)
    else if (sys_num == 18) {
        return current_task->app_base;
    }
    // API No 19: sys_malloc (Çekirdekten Dinamik Bellek İste)
    else if (sys_num == 19) {
        extern void* malloc(unsigned int size);
        return (unsigned int)malloc(arg1);
    }
    // API No 20: sys_free (Çekirdeğe Dinamik Belleği İade Et)
    else if (sys_num == 20) {
        extern void free(void* ptr);
        free((void*)arg1);
        return 0;
    }
    // API 21: sys_exec (Uygulama Baslat)
    else if (sys_num == 21) {
        extern int api_exec_app(const char*, const char*);
        unsigned int base = current_task->app_base;
        const char* real_name = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        const char* real_args = (unsigned int)arg2 < 0x100000 ? (const char*)(base + arg2) : (const char*)arg2;
        return api_exec_app(real_name, real_args);
    }
    // API 22: sys_get_cmd (Kullanıcının terminale yazdığı komutu çek)
    else if (sys_num == 22) {
        extern volatile int command_ready;
        extern char pending_command[];
        if (!command_ready) return 0;
        
        unsigned int base = current_task->app_base;
        char* real_buf = (unsigned int)arg1 < 0x100000 ? (char*)(base + arg1) : (char*)arg1;
        extern void strcpy(char*, const char*);
        strcpy(real_buf, pending_command);
        command_ready = 0; // Komut okundu, depoyu boşalt
        return 1;
    }
    // API 23: sys_get_process_list (Görev Yöneticisi)
    else if (sys_num == 23) {
        extern void get_process_list(char*);
        unsigned int base = current_task->app_base;
        char* real_buf = (unsigned int)arg1 < 0x100000 ? (char*)(base + arg1) : (char*)arg1;
        get_process_list(real_buf);
        return 1;
    }
    // API 24: sys_clear_terminal
    else if (sys_num == 24) {
        extern void api_clear_terminal(void);
        api_clear_terminal();
        return 1;
    }
    // API 25: sys_kill_task
    else if (sys_num == 25) {
        extern int task_to_kill;
        task_to_kill = arg1; // Ana döngüdeki cellat motorunu tetikler
        return 1;
    }
    // API No 26: sys_delete_file (Dosya Sil)
    else if (sys_num == 26) {
        extern int ardaos_delete_file(const char*, const char*);
        unsigned int base = current_task->app_base;
        const char* real_name = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        const char* real_ext = (unsigned int)arg2 < 0x100000 ? (const char*)(base + arg2) : (const char*)arg2;
        return ardaos_delete_file(real_name, real_ext);
    }
    // API No 27: sys_create_dir (Klasör Aç)
    else if (sys_num == 27) {
        extern int ardaos_create_dir(const char*);
        unsigned int base = current_task->app_base;
        const char* real_name = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        return ardaos_create_dir(real_name);
    }
    // API No 28: sys_list_files (Disk İçeriği)
    else if (sys_num == 28) {
        extern void ardaos_list_files(char*);
        unsigned int base = current_task->app_base;
        char* real_buf = (unsigned int)arg1 < 0x100000 ? (char*)(base + arg1) : (char*)arg1;
        ardaos_list_files(real_buf);
        return 1;
    }
    // API No 29: Donanım ve Çekirdek Kısayolları Motoru
    else if (sys_num == 29) {
        unsigned int base = current_task->app_base;
        char* real_buf = (unsigned int)arg2 < 0x100000 ? (char*)(base + arg2) : (char*)arg2;
        
        if (arg1 == 1) { extern void beep(void); beep(); }
        else if (arg1 == 2) { 
            extern void play_sound(unsigned int); extern void sleep(unsigned int); extern void nosound(void);
            play_sound(659); sleep(150); nosound(); sleep(50); play_sound(659); sleep(150); nosound(); sleep(150);
            play_sound(659); sleep(150); nosound(); sleep(150); play_sound(523); sleep(150); nosound(); sleep(50);
            play_sound(659); sleep(150); nosound(); sleep(150); play_sound(784); sleep(300); nosound(); sleep(300);
            play_sound(392); sleep(300); nosound(); sleep(300);
        }
        else if (arg1 == 3) {
            extern int arp_resolved;
            if (arp_resolved == 0) { extern void rtl8139_send_arp(void); rtl8139_send_arp(); }
            else { extern void rtl8139_send_ping(void); rtl8139_send_ping(); }
        }
        // YENİ ZIRH: Arka plan rengini değiştirmek için artık gui yapısını (Shared Memory) kullanıyoruz!
        else if (arg1 == 4 || arg1 == 5) {
            extern gui_state_t* gui;
            if (arg1 == 4) gui->current_bg_color = 0x000000AA;
            else if (arg1 == 5) gui->current_bg_color = 0x00AA0000;
            gui->force_redraw = 1;
        }
        else if (arg1 == 6) { // SAAT
            extern unsigned char bcd_to_bin(unsigned char); extern unsigned char get_rtc_register(int);
            unsigned char h = bcd_to_bin(get_rtc_register(0x04)); h = (h + 3) % 24;
            unsigned char m = bcd_to_bin(get_rtc_register(0x02)); unsigned char s = bcd_to_bin(get_rtc_register(0x00));
            extern void itoa(int, char*); extern void strcpy(char*, const char*); extern void strcat(char*, const char*);
            char hs[10], ms[10], ss[10]; itoa(h, hs); itoa(m, ms); itoa(s, ss);
            strcpy(real_buf, "Gercek Donanim Saati: "); strcat(real_buf, hs); strcat(real_buf, ":"); strcat(real_buf, ms); strcat(real_buf, ":"); strcat(real_buf, ss);
        }
        else if (arg1 == 7) { // UPTIME
            extern unsigned int timer_ticks; extern void itoa(int, char*); extern void strcpy(char*, const char*); extern void strcat(char*, const char*);
            char sec_str[10]; itoa(timer_ticks / 100, sec_str);
            strcpy(real_buf, "Sistem Calisma Suresi: "); strcat(real_buf, sec_str); strcat(real_buf, " saniye");
        }
        else if (arg1 == 8) { // RAM
            extern unsigned int total_used_memory; extern void itoa(int, char*); extern void strcpy(char*, const char*); extern void strcat(char*, const char*);
            char mem_str[16]; itoa(total_used_memory, mem_str);
            strcpy(real_buf, "Kullanilan RAM: "); strcat(real_buf, mem_str); strcat(real_buf, " / 4194304 Bayt (4 MB)");
        }
        else if (arg1 == 9) { // BELLEK HARİTASI (MEMMAP)
            extern void get_memory_map(char*);
            get_memory_map(real_buf);
        }
        return 1;
    }
    // API No 30: sys_set_window_text (Pencere İçi Metin Güncelleme)
    else if (sys_num == 30) {
        unsigned int base = current_task->app_base;
        const char* real_text = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        extern void api_set_window_text(const char*);
        api_set_window_text(real_text);
        return 1;
    }
    // API No 31: Ekran Kartı (Framebuffer) Erişim Köprüsü
    else if (sys_num == 31) {
        extern unsigned int* vesa_framebuffer;
        unsigned int** fb = (unsigned int**)arg1;
        int* w = (int*)arg2;
        int* h = (int*)arg3;
        *fb = vesa_framebuffer;
        *w = 1024;
        *h = 768;
        return 1;
    }
    // API No 32: Raw (Ham) Fare Verisi
    else if (sys_num == 32) {
        extern int mouse_x, mouse_y, mouse_left_button;
        int* mx = (int*)arg1;
        int* my = (int*)arg2;
        int* btn = (int*)arg3;
        *mx = mouse_x; *my = mouse_y; *btn = mouse_left_button;
        return 1;
    }
    // API No 33: Masaüstü Yöneticisi (WM) için Canlı Saat Köprüsü
    else if (sys_num == 33) {
        extern unsigned char get_rtc_register(int);
        extern unsigned char bcd_to_bin(unsigned char);
        unsigned char h = bcd_to_bin(get_rtc_register(0x04));
        unsigned char m = bcd_to_bin(get_rtc_register(0x02));
        h = (h + 3) % 24; // GMT+3 Türkiye Saati
        int* hr = (int*)arg1;
        int* mn = (int*)arg2;
        *hr = h; *mn = m;
        return 1;
    }
    // YENİ - API No 34: sys_sbrk (Uygulamalar için Dinamik Hafıza)
    else if (sys_num == 34) {
        extern unsigned int sys_sbrk(int);
        return sys_sbrk((int)arg1);
    }
    // YENİ - API No 35: sys_get_window_pos (Uygulamanın Ekrandaki Yerini Bulur)
    else if (sys_num == 35) {
        extern gui_state_t* gui;
        int win_id = (int)arg1;
        unsigned int base = current_task->app_base;
        int* px = (unsigned int)arg2 < 0x100000 ? (int*)(base + arg2) : (int*)arg2;
        int* py = (unsigned int)arg3 < 0x100000 ? (int*)(base + arg3) : (int*)arg3;
        int* pw = (unsigned int)arg4 < 0x100000 ? (int*)(base + arg4) : (int*)arg4;
        int* ph = (unsigned int)arg5 < 0x100000 ? (int*)(base + arg5) : (int*)arg5;
        
        if (win_id >= 0 && win_id < MAX_WINDOWS && gui->windows[win_id].is_open) {
            *px = gui->windows[win_id].x;
            *py = gui->windows[win_id].y;
            *pw = gui->windows[win_id].w;
            *ph = gui->windows[win_id].h;
            return 1;
        }
        return 0;
    }
    // YENİ - API No 36: sys_set_clipboard (Panoya Kopyala)
    else if (sys_num == 36) {
        extern char* system_clipboard; // Köprüyü İşaretçi (Pointer) olarak güncelle// Çekirdekteki panoya köprü kur!
        unsigned int base = current_task->app_base;
        const char* real_text = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        int i = 0;
        // Çekirdeğin güvenli panosuna bayt bayt kopyala
        while (real_text[i] != '\0' && i < 4095) { system_clipboard[i] = real_text[i]; i++; }
        system_clipboard[i] = '\0';
        return 1;
    }
    // YENİ - API No 37: sys_get_clipboard (Panodan Yapıştır)
    else if (sys_num == 37) {
        extern char* system_clipboard; // Köprüyü İşaretçi (Pointer) olarak güncelle// Çekirdekteki panoya köprü kur!
        unsigned int base = current_task->app_base;
        char* real_buf = (unsigned int)arg1 < 0x100000 ? (char*)(base + arg1) : (char*)arg1;
        int i = 0;
        // Panodaki veriyi uygulamanın belleğine fırlat
        while (system_clipboard[i] != '\0' && i < 4095) { real_buf[i] = system_clipboard[i]; i++; }
        real_buf[i] = '\0';
        return 1;
    }
    // API No 38: Buton Oluştur
    else if (sys_num == 38) {
        for (int i = 2; i < MAX_WINDOWS; i++) {
            if (gui->windows[i].is_open && gui->windows[i].owner_task_id == current_task->id) {
                int b = gui->windows[i].button_count;
                if (b < 20) {
                    gui->windows[i].button_x[b] = arg1; gui->windows[i].button_y[b] = arg2;
                    gui->windows[i].button_w[b] = arg3; gui->windows[i].button_h[b] = arg4;
                    gui->windows[i].button_in_titlebar[b] = 0;
                    
                    unsigned int base = current_task->app_base;
                    const char* text = (unsigned int)arg5 < 0x100000 ? (const char*)(base + arg5) : (const char*)arg5;
                    int k = 0; while (text[k] && k < 15) { gui->windows[i].button_text[b][k] = text[k]; k++; }
                    gui->windows[i].button_text[b][k] = '\0';
                    
                    gui->windows[i].button_state[b] = 0;
                    gui->windows[i].button_count++;
                    gui->force_redraw = 1;
                    return b; 
                }
            }
        }
        return -1;
    }
    // API No 39: Olay (Event) Dinle (FIFO Kuyruk Motoru)
    else if (sys_num == 39) {
        for (int i = 2; i < MAX_WINDOWS; i++) {
            if (gui->windows[i].is_open && gui->windows[i].owner_task_id == current_task->id) {
                if (gui->windows[i].event_count > 0) {
                    int e_type = gui->windows[i].event_type[0];
                    int e_id = gui->windows[i].event_id[0];
                    
                    for (int j = 1; j < gui->windows[i].event_count; j++) {
                        gui->windows[i].event_type[j-1] = gui->windows[i].event_type[j];
                        gui->windows[i].event_id[j-1] = gui->windows[i].event_id[j];
                    }
                    gui->windows[i].event_count--;
                    
                    unsigned int base = current_task->app_base;
                    int* ret_id = (unsigned int)arg1 < 0x100000 ? (int*)(base + arg1) : (int*)arg1;
                    *ret_id = e_id;
                    return e_type; // 1: Buton Tıklandı
                }
            }
        }
        return 0; // Olay yok
    }
    // API No 40: Klasör Listele (vfs_list_dir)
    else if (sys_num == 40) {
        extern int vfs_list_dir(const char* path, char* buffer);
        unsigned int base = current_task->app_base;
        const char* path = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        char* buf = (unsigned int)arg2 < 0x100000 ? (char*)(base + arg2) : (char*)arg2;
        return vfs_list_dir(path, buf);
    }
    // API No 41: GUI Butonlarını Temizle (Dinamik Arayüz İçin)
    else if (sys_num == 41) {
        for (int i = 2; i < MAX_WINDOWS; i++) {
            if (gui->windows[i].is_open && gui->windows[i].owner_task_id == current_task->id) {
                gui->windows[i].button_count = 0; // Eski butonları çöpe at
                gui->windows[i].event_count = 0;
                gui->windows[i].sel_start = -1;
                gui->force_redraw = 1;
                return 0;
            }
        }
        return -1;
    }
    // API No 43: sys_sleep (Görevi Uyut)
    else if (sys_num == 43) {
        extern void sleep_task(unsigned int ms);
        sleep_task(arg1);
        return 1;
    }
    // API No 44: Üst Mavi Başlık Barına Buton Ekle
    else if (sys_num == 44) {
        for (int i = 2; i < MAX_WINDOWS; i++) {
            if (gui->windows[i].is_open && gui->windows[i].owner_task_id == current_task->id) {
                int b = gui->windows[i].button_count;
                if (b < 20) {
                    gui->windows[i].button_x[b] = 0; gui->windows[i].button_y[b] = 0;
                    gui->windows[i].button_w[b] = 0; gui->windows[i].button_h[b] = 0;
                    gui->windows[i].button_in_titlebar[b] = 1;

                    unsigned int base = current_task->app_base;
                    const char* text = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
                    int k = 0; while (text[k] && k < 15) { gui->windows[i].button_text[b][k] = text[k]; k++; }
                    gui->windows[i].button_text[b][k] = '\0';

                    gui->windows[i].button_state[b] = 0;
                    gui->windows[i].button_count++;
                    gui->force_redraw = 1;
                    return b;
                }
            }
        }
        return -1;
    }
    // API No 45: Yol tabanlı dosya kopyalama (sys_copy_file)
    else if (sys_num == 45) {
        extern int ardaos_copy_file(const char*, const char*);
        unsigned int base = current_task->app_base;
        const char* real_src = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        const char* real_dst = (unsigned int)arg2 < 0x100000 ? (const char*)(base + arg2) : (const char*)arg2;
        return ardaos_copy_file(real_src, real_dst);
    }
    // API No 46: Yol tabanlı dosya/klasör silme (sys_delete_path)
    else if (sys_num == 46) {
        extern int ardaos_delete_path(const char*);
        unsigned int base = current_task->app_base;
        const char* real_path = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        return ardaos_delete_path(real_path);
    }
    // API No 47: Yol tabanlı dosya taşıma (sys_move_file)
    else if (sys_num == 47) {
        extern int ardaos_move_file(const char*, const char*);
        unsigned int base = current_task->app_base;
        const char* real_src = (unsigned int)arg1 < 0x100000 ? (const char*)(base + arg1) : (const char*)arg1;
        const char* real_dst = (unsigned int)arg2 < 0x100000 ? (const char*)(base + arg2) : (const char*)arg2;
        return ardaos_move_file(real_src, real_dst);
    }
    // Bilinmeyen API numarası gelirse hata kodu (-1) döndür
    return -1;
}
