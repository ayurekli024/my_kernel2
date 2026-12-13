#include "idt.h"
#include "io.h"
#include "graphics.h"
#include "task.h"
#include "../sdk/ardaos.h"

struct IDT_entry {
    unsigned short offset_lowerbits;
    unsigned short selector;
    unsigned char zero;
    unsigned char type_attr;
    unsigned short offset_higherbits;
} __attribute__((packed));

struct IDT_pointer {
    unsigned short limit;
    unsigned int base;
} __attribute__((packed));

struct IDT_entry idt[256];
struct IDT_pointer idt_ptr;

void idt_set_gate(unsigned char num, unsigned long base, unsigned short sel, unsigned char flags) {
    idt[num].offset_lowerbits = base & 0xFFFF;
    idt[num].offset_higherbits = (base >> 16) & 0xFFFF;
    idt[num].selector = sel;
    idt[num].zero = 0;
    idt[num].type_attr = flags;
}

void pic_remap(void) {
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02);
    outb(0x21, 0x01); outb(0xA1, 0x01);
    
    // MASTER PIC: Klavye (Bit 1), Slave (Bit 2) ve Ses Kartı IRQ5 (Bit 5) AÇIK
    outb(0x21, 0xD9);
    
    // SLAVE PIC: Fare (Bit 4) ve Ağ Kartı IRQ11 (Bit 3) AÇIK
    outb(0xA1, 0xE7);
}

extern void api_add_shape(int x, int y, int w, int h, unsigned int color);
extern char last_game_key;
extern void api_clear_shapes(void);
extern int api_create_window(const char* title, int w, int h);
extern int api_get_key(void);
extern int api_write_file(const char*, const char*, unsigned char*);
extern int api_read_file(const char*, const char*, unsigned char*);
extern void api_exit_app(void);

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

// =========================================================================
// ZEKİ CELLAT (RING-3 KORUMASI) & KERNEL PANIC MOTORU
// =========================================================================
void fault_handler(int int_no, int err_code) {
    (void)err_code;

    if (current_task != 0 && current_task->id >= 2U) {
        unsigned int cr2_addr = 0;
        if (int_no == 14) {
            __asm__ __volatile__ ("mov %%cr2, %0" : "=r" (cr2_addr));
        }

        unsigned int* fh_ebp = (unsigned int*)__builtin_frame_address(0);
        unsigned int* isr_ebp = (unsigned int*)fh_ebp[0];
        unsigned int fault_eip = isr_ebp[3];

        char msg[112] = "[ RING-3 HATA ] ";
        extern void strcat(char*, const char*);
        extern void itoa(int, char*);
        char num_buf[16];
        char hex_chars[] = "0123456789ABCDEF";

        strcat(msg, current_task->name);
        strcat(msg, " | INT:");
        itoa(int_no, num_buf);
        strcat(msg, num_buf);
        strcat(msg, " ERR:");
        itoa(err_code, num_buf);
        strcat(msg, num_buf);
        strcat(msg, " | EIP:0x");

        int idx = 0;
        while (msg[idx] != '\0') idx++;
        for (int i = 28; i >= 0; i -= 4) {
            msg[idx++] = hex_chars[(fault_eip >> i) & 0x0F];
        }
        msg[idx] = '\0';

        strcat(msg, " | CR2:0x");
        while (msg[idx] != '\0') idx++;
        for (int i = 28; i >= 0; i -= 4) {
            msg[idx++] = hex_chars[(cr2_addr >> i) & 0x0F];
        }
        msg[idx] = '\0';

        terminal_print(msg);

        extern void reset_clipping_rect(void);
        extern void mark_screen_dirty(void);
        extern void swap_buffers(void);
        reset_clipping_rect();
        mark_screen_dirty();
        draw_rect(0, 0, 1024, 24, 0x00AA0000);
        draw_string(10, 8, msg, 0x00FFFFFF, 0x00AA0000);
        swap_buffers();

        task_to_kill = (int)current_task->id;
        current_task->state = 1;

        while (1) {
            yield();
        }
        return;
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

    extern void swap_buffers(void);
    swap_buffers();

    while (1) {
        __asm__ __volatile__ ("cli; hlt");
    }
}

void init_idt(void) {
    idt_ptr.limit = (sizeof(struct IDT_entry) * 256) - 1;
    idt_ptr.base = (unsigned int)&idt;
    
    for (int i = 0; i < 32; i++) {
        idt_set_gate(i, (unsigned long)isr_default_ex, 0x08, 0x8E);
    }
    
    for (int i = 32; i < 256; i++) {
        idt_set_gate(i, (unsigned long)isr_default_int, 0x08, 0x8E);
    }
    
    idt_set_gate(0, (unsigned long)isr0, 0x08, 0x8E);
    idt_set_gate(8, (unsigned long)isr8, 0x08, 0x8E);
    idt_set_gate(13, (unsigned long)isr13, 0x08, 0x8E);
    idt_set_gate(14, (unsigned long)isr14, 0x08, 0x8E);
    idt_set_gate(32, (unsigned long)timer_handler, 0x08, 0x8E);
    idt_set_gate(33, (unsigned long)keyboard_handler, 0x08, 0x8E);

    extern void sb16_handler(void);
    idt_set_gate(37, (unsigned long)sb16_handler, 0x08, 0x8E);
    idt_set_gate(44, (unsigned long)mouse_handler, 0x08, 0x8E);

    extern void rtl8139_handler(void);
    idt_set_gate(43, (unsigned long)rtl8139_handler, 0x08, 0x8E);

    // DPL 3 (0xEE) ile Ring-3 uygulamalarına sistem çağrısı izni ver
    idt_set_gate(128, (unsigned long)syscall_handler, 0x08, 0xEE); 
    idt_set_gate(129, (unsigned long)yield_handler, 0x08, 0xEE);
    __asm__ __volatile__ ("lidt %0" : : "m" (idt_ptr));
}

// =========================================================================
// RING-3 İŞARETÇİ DOĞRULAYICI (CONFUSED-DEPUTY KORUMASI)
// =========================================================================
static void* resolve_user_ptr(unsigned int ptr, unsigned int size) {
    if (current_task == 0 || current_task->app_base == 0) return (void*)ptr;
    if (ptr == 0) return 0;

    // Eski 0-tabanlı ELF ofsetleri (64 KB sınırları içinde)
    if (ptr < 0x10000) {
        if (ptr + size > 0x10000) return 0;
        return (void*)(current_task->app_base + ptr);
    }

    if (ptr + size < ptr) return 0; // Tam sayı taşması koruması

    // 1. Dinamik Heap (sbrk) ve İzole User Stack (4 MB - 8 MB)
    if (ptr >= 0x00400000 && (ptr + size) <= 0x00800000) return (void*)ptr;

    // 2. Paylaşılan GUI / IPC alanı (14 MB - 16 MB)
    if (ptr >= 0x00E00000 && (ptr + size) <= 0x01000000) return (void*)ptr;

    // 3. Uygulama ELF Kod / Veri / BSS bölgesi (sdk/app.ld -> 0x02000000)
    if (ptr >= 0x02000000 && (ptr + size) <= 0x02400000) return (void*)ptr;

    // 4. Paylaşılan kütüphane uzayı (LIBC.SO -> 0x60000000)
    if (ptr >= 0x60000000 && (ptr + size) <= 0x60100000) return (void*)ptr;

    return 0;
}

// =========================================================================
// ARDAOS API MERKEZİ (SYSCALL ROUTER)
// =========================================================================
int syscall_handler_main(unsigned int sys_num, unsigned int arg1, unsigned int arg2, unsigned int arg3, unsigned int arg4, unsigned int arg5) {
    // API No 1: Nokta Çiz (put_pixel)
    if (sys_num == 1) {
        put_pixel(arg1, arg2, arg3);
        return 1;
    }
    
    // API No 2: Dikdörtgen Çiz (draw_rect)
    else if (sys_num == 2) {
        draw_rect(arg1, arg2, arg3, arg4, arg5);
        return 1; 
    }
    
    // API No 3: Ekrana Yazı Yaz (draw_string)
    else if (sys_num == 3) {
        const char* real_str = (const char*)resolve_user_ptr(arg3, 1);
        if (!real_str) return -1;
        draw_string(arg1, arg2, real_str, arg4, arg5);
        return 1;
    }

    // API No 4: Yield
    else if (sys_num == 4) {
        yield();
        return 1;
    }
    
    // API No 5: Masaüstüne Kalıcı Şekil Ekle
    else if (sys_num == 5) {
        api_add_shape(arg1, arg2, arg3, arg4, arg5);
        return 1;
    }
     
    // API No 6: Senkron Tuş Oku
    else if (sys_num == 6) {
        return api_get_key();
    }

    // API No 7: Kalıcı Şekilleri Temizle
    else if (sys_num == 7) {
        api_clear_shapes();
        return 1;
    }

    // API No 8: Dinamik Pencere Oluşturucu
    else if (sys_num == 8) {
        const char* real_title = (const char*)resolve_user_ptr(arg1, 1);
        if (!real_title) return -1;
        return api_create_window(real_title, arg2, arg3);
    }

    // API No 9: Manuel Çıkış (sys_exit)
    else if (sys_num == 9) {
        api_exit_app();
        return 1;
    }

    // API No 10: Dosya Yazma
    else if (sys_num == 10) {
        const char* real_name = (const char*)resolve_user_ptr(arg1, 1);
        const char* real_ext = (const char*)resolve_user_ptr(arg2, 1);
        unsigned char* real_data = (unsigned char*)resolve_user_ptr(arg3, 1);
        if (!real_name || !real_ext || !real_data) return -1;
        return api_write_file(real_name, real_ext, real_data);
    }
    
    // API No 11: sys_open
    else if (sys_num == 11) {
        const char* real_name = (const char*)resolve_user_ptr(arg1, 1);
        const char* real_ext = (const char*)resolve_user_ptr(arg2, 1);
        if (!real_name || !real_ext) return -1;
        extern int vfs_open(const char*, const char*);
        return vfs_open(real_name, real_ext);
    }

    // API No 12: Terminale Mesaj Yazdırma (sys_print)
    else if (sys_num == 12) {
        const char* real_msg = (const char*)resolve_user_ptr(arg1, 1);
        if (!real_msg) return -1;
        extern void api_print(const char*);
        api_print(real_msg);
        return 1;
    }

    // API No 13: Asenkron Tuş Okuma
    else if (sys_num == 13) {
        extern int api_poll_key(void);
        return api_poll_key();
    }

    // API No 14: Paylaşılan Bellek (Shared Memory)
    else if (sys_num == 14) {
        extern void* api_get_shared_memory(void);
        return (unsigned int)api_get_shared_memory();
    }

    // API No 15: sys_read
    else if (sys_num == 15) {
        if ((int)arg3 < 0) return -1;
        unsigned char* real_buffer = (unsigned char*)resolve_user_ptr(arg2, (unsigned int)arg3);
        if (!real_buffer) return -1;
        extern int vfs_read(int, unsigned char*, int);
        return vfs_read((int)arg1, real_buffer, (int)arg3);
    }
    
    // API No 16: sys_close
    else if (sys_num == 16) {
        extern void vfs_close(int);
        vfs_close((int)arg1);
        return 1;
    }

    // API No 17: sys_write
    else if (sys_num == 17) {
        if ((int)arg3 < 0) return -1;
        unsigned char* real_buffer = (unsigned char*)resolve_user_ptr(arg2, (unsigned int)arg3);
        if (!real_buffer) return -1;
        extern int vfs_write(int, unsigned char*, int);
        return vfs_write((int)arg1, real_buffer, (int)arg3);
    }

    // API No 18: sys_get_app_base
    else if (sys_num == 18) {
        return current_task->app_base;
    }

    // API No 19: sys_malloc
    else if (sys_num == 19) {
        extern void* malloc(unsigned int size);
        return (unsigned int)malloc(arg1);
    }

    // API No 20: sys_free (Sadece geçerli Kernel Heap blokları)
    else if (sys_num == 20) {
        if (arg1 >= 0x00800000 && arg1 < 0x00C00000) {
            extern void free(void* ptr);
            free((void*)arg1);
        }
        return 0;
    }

    // API No 21: sys_exec (Uygulama Başlat)
    else if (sys_num == 21) {
        extern int api_exec_app(const char*, const char*);
        const char* real_name = (const char*)resolve_user_ptr(arg1, 1);
        const char* real_args = arg2 != 0 ? (const char*)resolve_user_ptr(arg2, 1) : 0;
        if (!real_name || (arg2 != 0 && !real_args)) return -1;
        return api_exec_app(real_name, real_args);
    }

    // API No 22: sys_get_cmd
    else if (sys_num == 22) {
        extern volatile int command_ready;
        extern char pending_command[];
        if (!command_ready) return 0;
        
        char* real_buf = (char*)resolve_user_ptr(arg1, 256);
        if (!real_buf) return -1;
        extern void strcpy(char*, const char*);
        strcpy(real_buf, pending_command);
        command_ready = 0;
        return 1;
    }

    // API No 23: sys_get_process_list
    else if (sys_num == 23) {
        extern void get_process_list(char*);
        char* real_buf = (char*)resolve_user_ptr(arg1, 512);
        if (!real_buf) return -1;
        get_process_list(real_buf);
        return 1;
    }

    // API No 24: sys_clear_terminal
    else if (sys_num == 24) {
        extern void api_clear_terminal(void);
        api_clear_terminal();
        return 1;
    }

    // API No 25: sys_kill_task (PID 0 ve PID 1 korumalı)
    else if (sys_num == 25) {
        if ((int)arg1 >= 2) {
            task_to_kill = (int)arg1;
            return 1;
        }
        return -1;
    }

    // API No 26: sys_delete_file
    else if (sys_num == 26) {
        extern int ardaos_delete_file(const char*, const char*);
        const char* real_name = (const char*)resolve_user_ptr(arg1, 1);
        const char* real_ext = (const char*)resolve_user_ptr(arg2, 1);
        if (!real_name || !real_ext) return -1;
        return ardaos_delete_file(real_name, real_ext);
    }

    // API No 27: sys_create_dir
    else if (sys_num == 27) {
        extern int ardaos_create_dir(const char*);
        const char* real_name = (const char*)resolve_user_ptr(arg1, 1);
        if (!real_name) return -1;
        return ardaos_create_dir(real_name);
    }

    // API No 28: sys_list_files
    else if (sys_num == 28) {
        extern void ardaos_list_files(char*);
        char* real_buf = (char*)resolve_user_ptr(arg1, 512);
        if (!real_buf) return -1;
        ardaos_list_files(real_buf);
        return 1;
    }

    // API No 29: Donanım ve Çekirdek Kısayolları Motoru
    else if (sys_num == 29) {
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
        else if (arg1 == 4 || arg1 == 5) {
            if (arg1 == 4) gui->current_bg_color = 0x000000AA;
            else if (arg1 == 5) gui->current_bg_color = 0x00AA0000;
            gui->force_redraw = 1;
        }
        else if (arg1 == 6) { // SAAT
            char* real_buf = (char*)resolve_user_ptr(arg2, 64);
            if (!real_buf) return -1;
            extern unsigned char bcd_to_bin(unsigned char); extern unsigned char get_rtc_register(int);
            unsigned char h = bcd_to_bin(get_rtc_register(0x04)); h = (h + 3) % 24;
            unsigned char m = bcd_to_bin(get_rtc_register(0x02)); unsigned char s = bcd_to_bin(get_rtc_register(0x00));
            extern void itoa(int, char*); extern void strcpy(char*, const char*); extern void strcat(char*, const char*);
            char hs[10], ms[10], ss[10]; itoa(h, hs); itoa(m, ms); itoa(s, ss);
            strcpy(real_buf, "Gercek Donanim Saati: "); strcat(real_buf, hs); strcat(real_buf, ":"); strcat(real_buf, ms); strcat(real_buf, ":"); strcat(real_buf, ss);
        }
        else if (arg1 == 7) { // UPTIME
            char* real_buf = (char*)resolve_user_ptr(arg2, 64);
            if (!real_buf) return -1;
            extern unsigned int timer_ticks; extern void itoa(int, char*); extern void strcpy(char*, const char*); extern void strcat(char*, const char*);
            char sec_str[10]; itoa(timer_ticks / 100, sec_str);
            strcpy(real_buf, "Sistem Calisma Suresi: "); strcat(real_buf, sec_str); strcat(real_buf, " saniye");
        }
        else if (arg1 == 8) { // RAM
            char* real_buf = (char*)resolve_user_ptr(arg2, 64);
            if (!real_buf) return -1;
            extern unsigned int total_used_memory; extern void itoa(int, char*); extern void strcpy(char*, const char*); extern void strcat(char*, const char*);
            char mem_str[16]; itoa(total_used_memory, mem_str);
            strcpy(real_buf, "Kullanilan RAM: "); strcat(real_buf, mem_str); strcat(real_buf, " / 4194304 Bayt (4 MB)");
        }
        else if (arg1 == 9) { // BELLEK HARİTASI (MEMMAP)
            char* real_buf = (char*)resolve_user_ptr(arg2, 1024);
            if (!real_buf) return -1;
            extern void get_memory_map(char*);
            get_memory_map(real_buf);
        }
        return 1;
    }

    // API No 30: sys_set_window_text
    else if (sys_num == 30) {
        const char* real_text = (const char*)resolve_user_ptr(arg1, 1);
        if (!real_text) return -1;
        extern void api_set_window_text(const char*);
        api_set_window_text(real_text);
        return 1;
    }

    // API No 31: Ekran Kartı (Framebuffer) Erişim Köprüsü
    else if (sys_num == 31) {
        unsigned int** fb = (unsigned int**)resolve_user_ptr(arg1, sizeof(unsigned int*));
        int* w = (int*)resolve_user_ptr(arg2, sizeof(int));
        int* h = (int*)resolve_user_ptr(arg3, sizeof(int));
        if (!fb || !w || !h) return -1;
        extern unsigned int* vesa_framebuffer;
        *fb = vesa_framebuffer;
        *w = 1024;
        *h = 768;
        return 1;
    }

    // API No 32: Ham Fare Verisi
    else if (sys_num == 32) {
        int* mx = (int*)resolve_user_ptr(arg1, sizeof(int));
        int* my = (int*)resolve_user_ptr(arg2, sizeof(int));
        int* btn = (int*)resolve_user_ptr(arg3, sizeof(int));
        if (!mx || !my || !btn) return -1;
        extern int mouse_x, mouse_y, mouse_left_button;
        *mx = mouse_x; *my = mouse_y; *btn = mouse_left_button;
        return 1;
    }

    // API No 33: Canlı Saat Köprüsü
    else if (sys_num == 33) {
        int* hr = (int*)resolve_user_ptr(arg1, sizeof(int));
        int* mn = (int*)resolve_user_ptr(arg2, sizeof(int));
        if (!hr || !mn) return -1;
        extern unsigned char get_rtc_register(int);
        extern unsigned char bcd_to_bin(unsigned char);
        unsigned char h = bcd_to_bin(get_rtc_register(0x04));
        unsigned char m = bcd_to_bin(get_rtc_register(0x02));
        h = (h + 3) % 24;
        *hr = h; *mn = m;
        return 1;
    }

    // API No 34: sys_sbrk
    else if (sys_num == 34) {
        extern unsigned int sys_sbrk(int);
        return sys_sbrk((int)arg1);
    }

    // API No 35: sys_get_window_pos
    else if (sys_num == 35) {
        int win_id = (int)arg1;
        int* px = (int*)resolve_user_ptr(arg2, sizeof(int));
        int* py = (int*)resolve_user_ptr(arg3, sizeof(int));
        int* pw = (int*)resolve_user_ptr(arg4, sizeof(int));
        int* ph = (int*)resolve_user_ptr(arg5, sizeof(int));
        if (!px || !py || !pw || !ph) return -1;
        
        if (win_id >= 0 && win_id < MAX_WINDOWS && gui->windows[win_id].is_open) {
            *px = gui->windows[win_id].x;
            *py = gui->windows[win_id].y;
            *pw = gui->windows[win_id].w;
            *ph = gui->windows[win_id].h;
            return 1;
        }
        return 0;
    }

    // API No 36: sys_set_clipboard
    else if (sys_num == 36) {
        extern char* system_clipboard;
        const char* real_text = (const char*)resolve_user_ptr(arg1, 1);
        if (!real_text) return -1;
        int i = 0;
        while (real_text[i] != '\0' && i < 4095) { system_clipboard[i] = real_text[i]; i++; }
        system_clipboard[i] = '\0';
        return 1;
    }

    // API No 37: sys_get_clipboard
    else if (sys_num == 37) {
        extern char* system_clipboard;
        char* real_buf = (char*)resolve_user_ptr(arg1, 4096);
        if (!real_buf) return -1;
        int i = 0;
        while (system_clipboard[i] != '\0' && i < 4095) { real_buf[i] = system_clipboard[i]; i++; }
        real_buf[i] = '\0';
        return 1;
    }

    // API No 38: Buton Oluştur
    else if (sys_num == 38) {
        const char* text = (const char*)resolve_user_ptr(arg5, 1);
        if (!text) return -1;
        for (int i = 2; i < MAX_WINDOWS; i++) {
            if (gui->windows[i].is_open && gui->windows[i].owner_task_id == (int)current_task->id) {
                int b = gui->windows[i].button_count;
                if (b < 20) {
                    gui->windows[i].button_x[b] = arg1; gui->windows[i].button_y[b] = arg2;
                    gui->windows[i].button_w[b] = arg3; gui->windows[i].button_h[b] = arg4;
                    gui->windows[i].button_in_titlebar[b] = 0;
                    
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

    // API No 39: Olay (Event) Dinle
    else if (sys_num == 39) {
        int* ret_id = (int*)resolve_user_ptr(arg1, sizeof(int));
        if (!ret_id) return -1;
        for (int i = 2; i < MAX_WINDOWS; i++) {
            if (gui->windows[i].is_open && gui->windows[i].owner_task_id == (int)current_task->id) {
                if (gui->windows[i].event_count > 0) {
                    int e_type = gui->windows[i].event_type[0];
                    int e_id = gui->windows[i].event_id[0];
                    
                    for (int j = 1; j < gui->windows[i].event_count; j++) {
                        gui->windows[i].event_type[j-1] = gui->windows[i].event_type[j];
                        gui->windows[i].event_id[j-1] = gui->windows[i].event_id[j];
                    }
                    gui->windows[i].event_count--;
                    
                    *ret_id = e_id;
                    return e_type;
                }
            }
        }
        return 0;
    }

    // API No 40: Klasör Listele (vfs_list_dir)
    else if (sys_num == 40) {
        extern int vfs_list_dir(const char* path, char* buffer);
        const char* path = (const char*)resolve_user_ptr(arg1, 1);
        char* buf = (char*)resolve_user_ptr(arg2, 512);
        if (!path || !buf) return -1;
        return vfs_list_dir(path, buf);
    }

    // API No 41: GUI Butonlarını Temizle
    else if (sys_num == 41) {
        for (int i = 2; i < MAX_WINDOWS; i++) {
            if (gui->windows[i].is_open && gui->windows[i].owner_task_id == (int)current_task->id) {
                gui->windows[i].button_count = 0;
                gui->windows[i].event_count = 0;
                gui->windows[i].sel_start = -1;
                gui->force_redraw = 1;
                return 0;
            }
        }
        return -1;
    }

    // API No 43: sys_sleep
    else if (sys_num == 43) {
        extern void sleep_task(unsigned int ms);
        sleep_task(arg1);
        return 1;
    }

    // API No 44: Üst Mavi Başlık Barına Buton Ekle
    else if (sys_num == 44) {
        const char* text = (const char*)resolve_user_ptr(arg1, 1);
        if (!text) return -1;
        for (int i = 2; i < MAX_WINDOWS; i++) {
            if (gui->windows[i].is_open && gui->windows[i].owner_task_id == (int)current_task->id) {
                int b = gui->windows[i].button_count;
                if (b < 20) {
                    gui->windows[i].button_x[b] = 0; gui->windows[i].button_y[b] = 0;
                    gui->windows[i].button_w[b] = 0; gui->windows[i].button_h[b] = 0;
                    gui->windows[i].button_in_titlebar[b] = 1;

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
        const char* real_src = (const char*)resolve_user_ptr(arg1, 1);
        const char* real_dst = (const char*)resolve_user_ptr(arg2, 1);
        if (!real_src || !real_dst) return -1;
        return ardaos_copy_file(real_src, real_dst);
    }

    // API No 46: Yol tabanlı dosya/klasör silme (sys_delete_path)
    else if (sys_num == 46) {
        extern int ardaos_delete_path(const char*);
        const char* real_path = (const char*)resolve_user_ptr(arg1, 1);
        if (!real_path) return -1;
        return ardaos_delete_path(real_path);
    }

    // API No 47: Yol tabanlı dosya taşıma (sys_move_file)
    else if (sys_num == 47) {
        extern int ardaos_move_file(const char*, const char*);
        const char* real_src = (const char*)resolve_user_ptr(arg1, 1);
        const char* real_dst = (const char*)resolve_user_ptr(arg2, 1);
        if (!real_src || !real_dst) return -1;
        return ardaos_move_file(real_src, real_dst);
    }

    return -1;
}