/* c64os.c - C64 OS application runtime for the Oscar64 compiler.
 *
 * Builds a C64 OS main.o: a PRG loading at appbase ($0900) whose first ten
 * bytes are the five application vectors (init, msgcmd, willquit, freeze,
 * thaw), followed by code, data, bss and the software stack, all inside the
 * loaded file because C64 OS only allocates the pages the file covers.
 *
 * Zero-page strategy (measured on C64 OS 1.09 by crawling every instruction
 * reachable from the IRQ and NMI vectors in a RAM snapshot):
 *   - The interrupt path touches $02 $09 $10 $41-$44 $91 $A0-$A2 $C5 $C6
 *     $CB $CD $D8 $D9 $EB-$EE $F2-$F4 (reads and writes).
 *   - Compiler registers therefore move off $02 (__tmpy), $03-$0C (__tmp)
 *     and $43 (__regs). The remaining defaults $0D-$26 stay: the only
 *     interrupt access inside them is a read of $10 (timers progress flag),
 *     which can at worst skip a timer countdown tick during a C callback.
 *   - gfx.lib additionally owns $3F/$40 at IRQ time; neither is swapped.
 *   - Everything else C64 OS uses in these ranges is mainline-only, so the
 *     wrappers swap the full compiler register file with the OS's bytes
 *     around every KERNAL call ($0D-$3E and $45-$90).
 *
 * The application implements c64os_init/c64os_draw/c64os_msgcmd/
 * c64os_willquit; see c64os.h.
 */
#include <string.h>
#include "c64os.h"

#ifndef OSCAR_NATIVE_ALL
#error The C64 OS runtime requires native code (-n).
#endif
#ifndef __C64__
#error Select the C64 target (-tm=c64).
#endif
#ifndef OSCAR_TARGET_BIN
#error Build the C64 OS payload as a raw binary (-tf=bin).
#endif

/* Relocate compiler registers away from IRQ-touched zero page. __regs and
 * __sregs must stay adjacent ($45-$54 caller saved, $55-$90 callee saved). */
#pragma register(__tmpy, 0x27)
#pragma register(__tmp, 0x28)
#pragma register(__regs, 0x45)
#pragma register(__sregs, 0x55)

/* Retain the compiler's runtime helpers; entry is through the vector table. */
#include <crt.c>

#pragma section(appvec, 0)
#pragma section(startup, 0)
#pragma section(tail, 0)
#pragma region(zeropage, 0x32, 0x3f, , , {zeropage})
#pragma region(appvec, 0x0900, 0x090a, , , {appvec})
#pragma region(startup, 0x090a, 0x0960, , , {startup})
/* End of the application image. Keep it tight: C64 OS allocates the pages the
 * file covers from the same pool it later needs for loading Utilities (About
 * This App) and the next application on quit. With no free pages left, those
 * loads fail and the machine jams. build.sh checks the headroom. */
#ifndef C64OS_APP_END
#define C64OS_APP_END 0x67ff   /* tail byte at $67FF: last page $67 */
#endif
#pragma region(main, 0x0960, C64OS_APP_END, , , {code, data, bss, stack})
/* One initialized byte above the stack: the emitted image then covers
 * code, data, bss and stack, so C64 OS allocates all their pages. */
#pragma region(tail, C64OS_APP_END, C64OS_APP_END + 1, , , {tail})
#pragma stacksize(256)
#pragma heapsize(0)

#define C64OS_INITEXTERN C64OS_SDK_APP_INITEXTERN

/* Swap block A: $0D-$3E (FPARAMS, __ip, __accu, __addr, __sp, __fp, __tmpy,
 * __tmp, zeropage section). Swap block B: $45-$90 (__regs, __sregs). */
#define ZPA_BASE 0x0d
#define ZPA_LEN  0x32
#define ZPB_BASE 0x45
#define ZPB_LEN  0x4c
#define SLOT_LEN 0x80   /* 126 bytes plus padding; slot_calc uses a $80 stride */
#define MAX_DEPTH 4

/* KERNAL link table; initextern rewrites each 3-byte record into a JMP.
 * Lives in the data section: loaded bytes, rewritten in place, executable.
 * Record offsets are fixed: record i is at ext_table + 3*i. */
static char ext_table[] = {
    C64OS_SDK_KERNAL_SCREEN_LAYERPUSH_LINK, /*  0 */
    C64OS_SDK_KERNAL_SCREEN_MARKREDRAW_LINK, /*  3 */
    C64OS_SDK_KERNAL_SERVICE_QUITAPP_LINK, /*  6 */
    C64OS_SDK_KERNAL_TOOLKIT_SETCTX_LINK, /*  9 */
    C64OS_SDK_KERNAL_SCREEN_SETDPROPS_LINK, /* 12 */
    C64OS_SDK_KERNAL_SCREEN_SETLRC_LINK, /* 15 */
    C64OS_SDK_KERNAL_SCREEN_CTXCLEAR_LINK, /* 18 */
    C64OS_SDK_KERNAL_SCREEN_CTXDRAW_LINK, /* 21 */
    C64OS_SDK_KERNAL_INPUT_READKPRNT_LINK, /* 24 */
    C64OS_SDK_KERNAL_INPUT_DEQKPRNT_LINK, /* 27 */
    C64OS_SDK_KERNAL_SERVICE_LOADLIB_LINK, /* 30 */
    C64OS_SDK_KERNAL_SERVICE_UNLDLIB_LINK, /* 33 */
    C64OS_SDK_KERNAL_SERVICE_SETGFX_LINK, /* 36 */
    C64OS_SDK_KERNAL_SERVICE_SETFLAGS_LINK, /* 39 */
    C64OS_SDK_KERNAL_SERVICE_ALERT_LINK, /* 42 */
    C64OS_SDK_KERNAL_INPUT_READMOUSE_LINK, /* 45 */
    C64OS_SDK_KERNAL_TIMERS_TIMEQUE_LINK, /* 48 */
    0xff                /* terminator */
};

static char c64os_os_a[ZPA_LEN];               /* OS zero page while C runs */
static char c64os_os_b[ZPB_LEN];
static char c64os_slots[MAX_DEPTH * SLOT_LEN]; /* C registers per OS call depth */
static char c64os_depth;
static void *c64os_tgt;                        /* C target for c64os_enter */
static char c64os_arg_a, c64os_arg_x, c64os_arg_y;
static char c64os_mouse_empty;
static char c64os_msg_cmd, c64os_msg_x, c64os_msg_ret, c64os_msg_handled;
static char *c64os_stack_base;                 /* set by the init thunk */
static char *c64os_stack_top;                  /* StackEnd: below static frames */
static char c64os_bounce[256];                 /* os_present color copy */
static bool c64os_gfx_loaded;

/**
 * @brief Compute the C register save slot for the current depth.
 * @return A = slot address low byte, X = high byte (c64os_slots + (depth-1)*0x80).
 */
__asm c64os_slot_calc
{
    lda c64os_depth
    sec
    sbc #1
    lsr               // A = (depth-1)>>1, C = (depth-1)&1
    tay
    lda #0
    ror               // A = ((depth-1)&1) * 0x80
    clc
    adc #<c64os_slots
    pha
    tya
    adc #>c64os_slots
    tax
    pla
    rts
}

/** @brief Save the live C registers into the current depth's slot. */
__asm c64os_slot_save
{
    jsr c64os_slot_calc
    sta l_sa + 1
    stx l_sa + 2
    clc
    adc #ZPA_LEN
    sta l_sb + 1
    txa
    adc #0
    sta l_sb + 2
    ldx #0
l_la:
    lda ZPA_BASE, x
l_sa:
    sta $ffff, x
    inx
    cpx #ZPA_LEN
    bne l_la
    ldx #0
l_lb:
    lda ZPB_BASE, x
l_sb:
    sta $ffff, x
    inx
    cpx #ZPB_LEN
    bne l_lb
    rts
}

/** @brief Restore the C registers from the current depth's slot. */
__asm c64os_slot_load
{
    jsr c64os_slot_calc
    sta l_ra + 1
    stx l_ra + 2
    clc
    adc #ZPA_LEN
    sta l_rb + 1
    txa
    adc #0
    sta l_rb + 2
    ldx #0
l_ra:
    lda $ffff, x
    sta ZPA_BASE, x
    inx
    cpx #ZPA_LEN
    bne l_ra
    ldx #0
l_rb:
    lda $ffff, x
    sta ZPB_BASE, x
    inx
    cpx #ZPB_LEN
    bne l_rb
    rts
}

/**
 * @brief Enter C from an OS callback: swap zero page and call *c64os_tgt.
 * @note Depth 0 gets a fresh software stack; nested entries continue below
 * the outer C frame saved by the last wrapper's c64os_to_os.
 */
__asm c64os_enter
{
    cld
    ldx #0
l_soa:
    lda ZPA_BASE, x
    sta c64os_os_a, x
    inx
    cpx #ZPA_LEN
    bne l_soa
    ldx #0
l_sob:
    lda ZPB_BASE, x
    sta c64os_os_b, x
    inx
    cpx #ZPB_LEN
    bne l_sob
    lda c64os_depth
    beq l_fresh
    jsr c64os_slot_load
    inc c64os_depth
    jmp l_go
l_fresh:
    inc c64os_depth
    lda #<StackEnd - 2
    sta __sp
    lda #>StackEnd - 2
    sta __sp + 1
l_go:
    jsr l_call
    dec c64os_depth
    ldx #0
l_loa:
    lda c64os_os_a, x
    sta ZPA_BASE, x
    inx
    cpx #ZPA_LEN
    bne l_loa
    ldx #0
l_lob:
    lda c64os_os_b, x
    sta ZPB_BASE, x
    inx
    cpx #ZPB_LEN
    bne l_lob
    rts
l_call:
    jmp (c64os_tgt)
}

/** @brief Leave C before a KERNAL call: park C registers, restore OS bytes. */
__asm c64os_to_os
{
    jsr c64os_slot_save
    ldx #0
l_la:
    lda c64os_os_a, x
    sta ZPA_BASE, x
    inx
    cpx #ZPA_LEN
    bne l_la
    ldx #0
l_lb:
    lda c64os_os_b, x
    sta ZPB_BASE, x
    inx
    cpx #ZPB_LEN
    bne l_lb
    rts
}

/** @brief Return to C after a KERNAL call: keep OS updates, restore C. */
__asm c64os_from_os
{
    ldx #0
l_sa:
    lda ZPA_BASE, x
    sta c64os_os_a, x
    inx
    cpx #ZPA_LEN
    bne l_sa
    ldx #0
l_sb:
    lda ZPB_BASE, x
    sta c64os_os_b, x
    inx
    cpx #ZPB_LEN
    bne l_sb
    jmp c64os_slot_load
}

/* --- KERNAL call stubs: run with the OS's zero page in place --- */

__asm c64os_sys_layerpush
{
    jsr c64os_to_os
    ldx c64os_arg_x
    ldy c64os_arg_y
    jsr ext_table + 0
    jmp c64os_from_os
}

__asm c64os_sys_markredraw
{
    jsr c64os_to_os
    ldx c64os_arg_x
    jsr ext_table + 3
    jmp c64os_from_os
}

__asm c64os_sys_quitapp
{
    jsr c64os_to_os
    jsr ext_table + 6
    jmp c64os_from_os
}

__asm c64os_sys_setctx
{
    jsr c64os_to_os
    ldx c64os_arg_x
    ldy c64os_arg_y
    jsr ext_table + 9
    jmp c64os_from_os
}

__asm c64os_sys_setdprops
{
    jsr c64os_to_os
    ldx c64os_arg_x
    ldy c64os_arg_y
    jsr ext_table + 12
    jmp c64os_from_os
}

__asm c64os_sys_setlrc_row
{
    jsr c64os_to_os
    ldx c64os_arg_x
    ldy c64os_arg_y
    clc
    jsr ext_table + 15
    jmp c64os_from_os
}

__asm c64os_sys_setlrc_col
{
    jsr c64os_to_os
    ldx c64os_arg_x
    ldy c64os_arg_y
    sec
    jsr ext_table + 15
    jmp c64os_from_os
}

__asm c64os_sys_ctxclear
{
    jsr c64os_to_os
    lda c64os_arg_a
    jsr ext_table + 18
    jmp c64os_from_os
}

__asm c64os_sys_ctxdraw
{
    jsr c64os_to_os
    lda c64os_arg_a
    jsr ext_table + 21
    jmp c64os_from_os
}

__asm c64os_sys_ctxdrawstr
{
    jsr c64os_to_os
    lda c64os_arg_x
    sta l_ld + 1
    lda c64os_arg_y
    sta l_ld + 2
l_loop:
l_ld:
    lda $ffff
    beq l_done
    jsr ext_table + 21
    inc l_ld + 1
    bne l_loop
    inc l_ld + 2
    jmp l_loop
l_done:
    jmp c64os_from_os
}

__asm c64os_sys_readkprnt
{
    jsr c64os_to_os
    jsr ext_table + 24
    sta c64os_arg_a
    lda #0
    rol               // A = 1 when carry set: queue was empty
    sta c64os_arg_y
    jmp c64os_from_os
}

__asm c64os_sys_deqkprnt
{
    jsr c64os_to_os
    jsr ext_table + 27
    jmp c64os_from_os
}

__asm c64os_sys_readmouse
{
    jsr c64os_to_os
    jsr ext_table + 45
    sta c64os_arg_a
    stx c64os_arg_x
    sty c64os_arg_y
    lda #0
    rol
    sta c64os_mouse_empty
    jmp c64os_from_os
}

__asm c64os_sys_timequeue
{
    jsr c64os_to_os
    ldx c64os_arg_x
    ldy c64os_arg_y
    jsr ext_table + 48
    lda #0
    rol
    sta c64os_arg_a
    jmp c64os_from_os
}

__asm c64os_sys_loadgfx
{
    jsr c64os_to_os
    // Exceptions unwind to this OS-side frame, before restoring C registers.
    jsr $03bc
    lda #<l_failed
    ldx #>l_failed
    jsr $03ca
    lda #3
    ldx #$47          // PETSCII "gf"
    ldy #$46
    jsr ext_table + 30
    dec $c7
    sta c64os_arg_a
    jmp c64os_from_os
l_failed:
    lda #0
    sta c64os_arg_a
    jmp c64os_from_os
}

__asm c64os_sys_unloadgfx
{
    jsr c64os_to_os
    lda #<C64OS_SDK_SERVICE_SLUNLOAD
    ldx #$47
    ldy #$46
    jsr ext_table + 33
    jmp c64os_from_os
}

__asm c64os_sys_setgfx
{
    jsr c64os_to_os
    ldx c64os_arg_x
    ldy c64os_arg_y
    jsr ext_table + 36
    jmp c64os_from_os
}

__asm c64os_sys_setflags
{
    jsr c64os_to_os
    lda c64os_arg_a
    jsr ext_table + 39
    jmp c64os_from_os
}

__asm c64os_sys_alert
{
    jsr c64os_to_os
    jsr ext_table + 42
    jmp c64os_from_os
}

__asm c64os_bitmap_copy
{
    lda c64os_arg_x
    sta l_read + 1
    sta l_tailread + 1
    lda c64os_arg_y
    sta l_read + 2
    lda #$e0
    sta l_write + 2
    ldx #31
    ldy #0
l_page:
l_read:
    lda $ffff, y
l_write:
    sta $e000, y
    iny
    bne l_page
    inc l_read + 2
    inc l_write + 2
    dex
    bne l_page
    lda l_read + 2
    sta l_tailread + 2
l_tail:
l_tailread:
    lda $ffff, y
    sta $ff00, y
    iny
    cpy #$40         // Exactly 8000 bytes; preserve sprites and IRQ vectors.
    bne l_tail
    rts
}

/**
 * @brief Copy the compositing buffers to the visible screen immediately.
 * @note Ported from the llvm-mos UNO port: C64 OS presents buffers only at
 * the end of an event-loop pass, so long work inside one event shows nothing
 * until this is called. Touches no compiler zero page; stops at $DFE7
 * because the mouse sprite pointers live at $DFF8.
 */
__asm c64os_present_impl
{
    php
    sei
    lda $01
    pha
    and #$f8
    ora #$04          // all RAM: $DC00 and $D800 are the RAM under I/O
    sta $01
    ldx #0
l_c1:
    lda $0400, x
    sta $dc00, x
    lda $0500, x
    sta $dd00, x
    lda $0600, x
    sta $de00, x
    inx
    bne l_c1
l_c2:
    lda $0700, x
    sta $df00, x
    inx
    cpx #$e8
    bne l_c2
    // Colors: RAM $D800 -> color RAM, one page at a time through a bounce
    // buffer, flipping the bank between read and write.
    lda #$d8
    sta l_rd + 2
    sta l_wr + 2
    ldy #4
l_pg:
    ldx #0
l_rd:
    lda $d800, x
    sta c64os_bounce, x
    inx
    bne l_rd
    lda $01
    ora #$01          // %101: I/O in
    sta $01
l_cp:
    lda c64os_bounce, x
l_wr:
    sta $d800, x
    inx
    bne l_cp
    lda $01
    and #$f8
    ora #$04
    sta $01
    inc l_rd + 2
    inc l_wr + 2
    dey
    bne l_pg
    pla
    sta $01
    plp
    rts
}

/**
 * @brief Copy one 8-byte glyph of the OS font (RAM under I/O at $D000).
 * @note Inputs: c64os_arg_a = screen code, c64os_arg_x/y = destination.
 * Works with I/O visible or hidden; restores $01 and the interrupt flag.
 */
__asm c64os_glyph_impl
{
    lda c64os_arg_x
    sta l_wr + 1
    lda c64os_arg_y
    sta l_wr + 2
    lda #0
    sta l_rd + 2
    lda c64os_arg_a
    asl
    rol l_rd + 2
    asl
    rol l_rd + 2
    asl
    rol l_rd + 2
    sta l_rd + 1
    lda l_rd + 2
    ora #$d0
    sta l_rd + 2
    php
    sei
    lda $01
    pha
    and #$f8
    ora #$04          // all RAM: the font under I/O becomes readable
    sta $01
    ldx #0
l_rd:
    lda $d000, x
l_wr:
    sta $ffff, x
    inx
    cpx #8
    bne l_rd
    pla
    sta $01
    plp
    rts
}

/* --- C-callable wrappers --- */

void os_layerpush(struct C64OSLayer *layer)
{
    c64os_arg_x = (char)(unsigned)layer;
    c64os_arg_y = (char)((unsigned)layer >> 8);
    __asm volatile { jsr c64os_sys_layerpush }
}

void os_markredraw(char layer_index)
{
    c64os_arg_x = layer_index;
    __asm volatile { jsr c64os_sys_markredraw }
}

bool os_timequeue(struct C64OSTimer *timer)
{
    c64os_arg_x = (char)(unsigned)timer;
    c64os_arg_y = (char)((unsigned)timer >> 8);
    __asm volatile { jsr c64os_sys_timequeue }
    return !c64os_arg_a;
}

void os_quitapp(void)
{
    __asm volatile { jsr c64os_sys_quitapp }
}

void os_setctx(const struct C64OSDrawCtx *ctx)
{
    c64os_arg_x = (char)(unsigned)ctx;
    c64os_arg_y = (char)((unsigned)ctx >> 8);
    __asm volatile { jsr c64os_sys_setctx }
}

void os_setdprops(char flags, char color)
{
    c64os_arg_x = flags;
    c64os_arg_y = color;
    __asm volatile { jsr c64os_sys_setdprops }
}

void os_setlrc_row(unsigned row)
{
    c64os_arg_x = (char)row;
    c64os_arg_y = (char)(row >> 8);
    __asm volatile { jsr c64os_sys_setlrc_row }
}

void os_setlrc_col(unsigned col)
{
    c64os_arg_x = (char)col;
    c64os_arg_y = (char)(col >> 8);
    __asm volatile { jsr c64os_sys_setlrc_col }
}

void os_ctxclear(char fill)
{
    c64os_arg_a = fill;
    __asm volatile { jsr c64os_sys_ctxclear }
}

void os_ctxdraw(char petscii)
{
    c64os_arg_a = petscii;
    __asm volatile { jsr c64os_sys_ctxdraw }
}

void os_ctxdraw_str(const char *petscii)
{
    c64os_arg_x = (char)(unsigned)petscii;
    c64os_arg_y = (char)((unsigned)petscii >> 8);
    __asm volatile { jsr c64os_sys_ctxdrawstr }
}

char os_readkprnt(bool *empty)
{
    __asm volatile { jsr c64os_sys_readkprnt }
    *empty = c64os_arg_y != 0;
    return c64os_arg_a;
}

void os_deqkprnt(void)
{
    __asm volatile { jsr c64os_sys_deqkprnt }
}

void os_present(void)
{
    __asm volatile { jsr c64os_present_impl }
}

bool os_gfx_load(void)
{
    if (!c64os_gfx_loaded) {
        __asm volatile { jsr c64os_sys_loadgfx }
        c64os_gfx_loaded = c64os_arg_a != 0;
    }
    return c64os_gfx_loaded;
}

void os_gfx_unload(void)
{
    if (c64os_gfx_loaded) {
        os_gfx_flags(C64OS_REDRAW_FLAGS & ~C64OS_GFX_FULLSCREEN);
        C64OS_GFX_SPLIT = 24;
        C64OS_HIMEM_USE = 0;
        __asm volatile { jsr c64os_sys_unloadgfx }
        c64os_gfx_loaded = false;
    }
}

void os_gfx_set(const struct C64OSGfxCtx *ctx)
{
    c64os_arg_x = (char)(unsigned)ctx;
    c64os_arg_y = (char)((unsigned)ctx >> 8);
    __asm volatile { jsr c64os_sys_setgfx }
}

void os_gfx_flags(char flags)
{
    c64os_arg_a = flags;
    __asm volatile { jsr c64os_sys_setflags }
}

void os_gfx_bitmap(const char *bitmap)
{
    c64os_arg_x = (char)(unsigned)bitmap;
    c64os_arg_y = (char)((unsigned)bitmap >> 8);
    __asm volatile { jsr c64os_bitmap_copy }
}

void os_alert(void)
{
    __asm volatile { jsr c64os_sys_alert }
}

void c64os_font_glyph(char *dst, char screencode)
{
    c64os_arg_a = screencode;
    c64os_arg_x = (char)(unsigned)dst;
    c64os_arg_y = (char)((unsigned)dst >> 8);
    __asm volatile { jsr c64os_glyph_impl }
}

/* --- Direct buffer drawing: no KERNAL calls, no zero-page swaps --- */

char c64os_scrcode(char petscii)
{
    if (petscii < 0x20)
        return petscii + 0x80;
    if (petscii < 0x40)
        return petscii;
    if (petscii < 0x60)
        return petscii - 0x40;
    if (petscii < 0x80)
        return petscii - 0x20;
    if (petscii < 0xa0)
        return petscii + 0x40;
    if (petscii < 0xc0)
        return petscii - 0x40;
    return petscii - 0x80;
}

void c64os_put_text(char row, char col, char color, const char *petscii)
{
    unsigned offset = (unsigned)row * C64OS_SCREEN_COLS + col;
    char *scr = C64OS_SCRBUF + offset;
    char *clr = C64OS_COLBUF + offset;

    while (*petscii) {
        *scr++ = c64os_scrcode(*petscii++);
        *clr++ = color;
    }
}

void c64os_clear_text(char color, char petscii_fill)
{
    char fill = c64os_scrcode(petscii_fill);

    memset(C64OS_SCRBUF, fill, 1000);
    memset(C64OS_COLBUF, color, 1000);
}

/**
 * @brief Count software stack bytes never used since launch.
 * @return Bytes from the bottom of the stack still holding the $A5 sentinel.
 * @note Scans only up to StackEnd: the linker places static call frames
 * above it, inside the stack section, and they must not be counted.
 */
unsigned c64os_stack_free(void)
{
    unsigned limit = c64os_stack_top - c64os_stack_base;
    unsigned n = 0;

    while (n < limit && c64os_stack_base[n] == 0xa5)
        n++;
    return n;
}

/* --- Vector thunks: called raw by C64 OS, enter C through c64os_enter --- */

static void c64os_msg_glue(void)
{
    bool handled = false;
    c64os_msg_ret = c64os_msgcmd(c64os_msg_cmd, c64os_msg_x, &handled);
    c64os_msg_handled = handled ? 1 : 0;
}

static void c64os_key_glue(void)
{
    /* The layer kprnt call is a notification; fetch the actual event from
     * the queue (the event loop dequeues it after dispatch). */
    bool empty = false;
    char key = os_readkprnt(&empty);

    c64os_msg_handled = (!empty && c64os_key(key)) ? 1 : 0;
}

static void c64os_mouse_glue(void)
{
    __asm volatile { jsr c64os_sys_readmouse }
    c64os_msg_handled = !c64os_mouse_empty &&
        c64os_mouse((unsigned)c64os_arg_x + ((c64os_arg_a & 0x80) ? 256 : 0),
                     c64os_arg_y, c64os_arg_a);
}

__export void c64os_init_thunk(void)
{
    __asm volatile {
        ldx #<ext_table
        ldy #>ext_table
        jsr C64OS_INITEXTERN

        // Fill the software stack with a sentinel so its high-water mark
        // can be read back with c64os_stack_free() (llvm-mos UNO pattern).
        // Stop exactly at StackEnd: the static call frames follow it.
        lda #<StackStart
        sta c64os_stack_base
        sta l_fill + 1
        lda #>StackStart
        sta c64os_stack_base + 1
        sta l_fill + 2
        lda #<StackEnd
        sta c64os_stack_top
        lda #>StackEnd
        sta c64os_stack_top + 1
    l_loop:
        lda #$a5
    l_fill:
        sta $ffff
        inc l_fill + 1
        bne l_check
        inc l_fill + 2
    l_check:
        lda l_fill + 1
        cmp #<StackEnd
        bne l_loop
        lda l_fill + 2
        cmp #>StackEnd
        bne l_loop

        lda #<c64os_init
        sta c64os_tgt
        lda #>c64os_init
        sta c64os_tgt + 1
        jsr c64os_enter
    }
}

__export void c64os_msg_thunk(void)
{
    /* A = message command, X = argument; reply in A, carry clear = handled */
    __asm volatile {
        // gfx.lib sends mc_rflg from its ISR. Never enter C at IRQ time.
        cmp #<MC_RFLG
        beq l_state
        // setgfx can send mc_hmem inside a C menu callback. Do not reenter it.
        cmp #<MC_HMEM
        bne l_notflags
    l_state:
        clc
        rts
    l_notflags:
        // Fullscreen input bypasses layer vectors and arrives as messages.
        cmp #<MC_KPRT
        bne l_notkey
        jmp c64os_kprnt_thunk
    l_notkey:
        cmp #<MC_MOUS
        bne l_message
        jmp c64os_mouse_thunk
    l_message:
        sta c64os_msg_cmd
        stx c64os_msg_x
        lda #<c64os_msg_glue
        sta c64os_tgt
        lda #>c64os_msg_glue
        sta c64os_tgt + 1
        jsr c64os_enter
        lda c64os_msg_handled
        eor #1
        lsr               // carry clear when handled
        lda c64os_msg_ret
    }
}

__export void c64os_quit_thunk(void)
{
    __asm volatile {
        lda #<c64os_willquit
        sta c64os_tgt
        lda #>c64os_willquit
        sta c64os_tgt + 1
        jsr c64os_enter
    }
}

__export void c64os_draw_thunk(void)
{
    __asm volatile {
        lda #<c64os_draw
        sta c64os_tgt
        lda #>c64os_draw
        sta c64os_tgt + 1
        jsr c64os_enter
    }
}

__export void c64os_timer_thunk(void)
{
    __asm volatile {
        lda #<c64os_tick
        sta c64os_tgt
        lda #>c64os_tick
        sta c64os_tgt + 1
        jsr c64os_enter
    }
}

__export void c64os_kprnt_thunk(void)
{
    /* Notification that a printable key event is queued; carry clear = handled */
    __asm volatile {
        lda #<c64os_key_glue
        sta c64os_tgt
        lda #>c64os_key_glue
        sta c64os_tgt + 1
        jsr c64os_enter
        lda c64os_msg_handled
        eor #1
        lsr               // carry clear when handled
    }
}

__export void c64os_mouse_thunk(void)
{
    __asm volatile {
        lda #<c64os_mouse_glue
        sta c64os_tgt
        lda #>c64os_mouse_glue
        sta c64os_tgt + 1
        jsr c64os_enter
        lda c64os_msg_handled
        eor #1
        lsr
    }
}

/* --- The application vector table at $0900 --- */

/* A typedef, not an inline "(void (*)(void))" cast: Oscar64 1.32.273 (the
 * current release) cannot parse that abstract declarator. */
typedef void (*c64os_vector_fn)(void);

#pragma data(appvec)
__export const c64os_vector_fn c64os_vectors[5] = {
    c64os_init_thunk,
    c64os_msg_thunk,
    c64os_quit_thunk,
    (c64os_vector_fn)C64OS_SDK_SERVICE_RAW_RTS,
    (c64os_vector_fn)C64OS_SDK_SERVICE_RAW_RTS
};
#pragma data(data)

/* Sentinel: last initialized byte, so the emitted binary covers bss and
 * the software stack and C64 OS allocates all the pages they occupy. */
#pragma data(tail)
__export const char c64os_tail = 0x00;
#pragma data(data)

/* The vector table is the real entry; crt.c's startup needs a main(). */
int main(void)
{
    return 0;
}
