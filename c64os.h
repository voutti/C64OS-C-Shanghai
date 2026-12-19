/* c64os.h - C64 OS application API for the Oscar64 runtime (c64os.c).
 *
 * The application provides callbacks (see bottom) and may call the
 * os_* wrappers. All wrappers swap the compiler's zero-page registers out
 * and the OS's workspace back in around the KERNAL call, so they may be
 * called freely from any callback.
 */
#ifndef C64OS_H
#define C64OS_H

#include <stddef.h>
#include "generated/c64os_sdk.h"

/* Message commands. Graphics-state notifications are handled in assembly. */
#define MC_MNU   C64OS_SDK_APP_MC_MNU
#define MC_MENQ  C64OS_SDK_APP_MC_MENQ
#define MC_COL   C64OS_SDK_APP_MC_COL
#define MC_MOUS  C64OS_SDK_APP_MC_MOUS
#define MC_KPRT  C64OS_SDK_APP_MC_KPRT
#define MC_RFLG  C64OS_SDK_APP_MC_RFLG
#define MC_HMEM  C64OS_SDK_APP_MC_HMEM

/* No flags means enabled; the SDK defines the two flag bits. */
#define MNU_ENABLED  0x00
#define MNU_DIS      C64OS_SDK_APP_MNU_DIS
#define MNU_SEL      C64OS_SDK_APP_MNU_SEL

/* Draw property flags. */
#define D_CRSR_H  C64OS_SDK_CTXDRAW_D_CRSR_H
#define D_PETSCR  C64OS_SDK_CTXDRAW_D_PETSCR
#define D_REVERS  C64OS_SDK_CTXDRAW_D_REVERS

/* Color codes. */
#define C_BLACK  C64OS_SDK_COLORS_CBLACK
#define C_WHITE  C64OS_SDK_COLORS_CWHITE
#define C_RED    C64OS_SDK_COLORS_CRED
#define C_CYAN   C64OS_SDK_COLORS_CCYAN
#define C_PURPLE C64OS_SDK_COLORS_CPURPLE
#define C_GREEN  C64OS_SDK_COLORS_CGREEN
#define C_BLUE   C64OS_SDK_COLORS_CBLUE
#define C_YELLOW C64OS_SDK_COLORS_CYELLOW
#define C_ORANGE C64OS_SDK_COLORS_CORANGE
#define C_BROWN  C64OS_SDK_COLORS_CBROWN
#define C_LRED   C64OS_SDK_COLORS_CLRED
#define C_DGREY  C64OS_SDK_COLORS_CDGREY
#define C_MGREY  C64OS_SDK_COLORS_CMGREY
#define C_LGREEN C64OS_SDK_COLORS_CLGREEN
#define C_LBLUE  C64OS_SDK_COLORS_CLBLUE
#define C_LGREY  C64OS_SDK_COLORS_CLGREY

/* Screen layer struct (pushed with os_layerpush). The index byte is
 * filled in by layerpush and is the argument for os_markredraw. */
struct C64OSLayer {
    void *draw;      /* draw notification, use c64os_draw_thunk */
    void *mouse;     /* mouse event notification or C64OS_SEC_RTS */
    void *kcmd;      /* key command notification or C64OS_SEC_RTS */
    void *kprnt;     /* printable key notification or C64OS_SEC_RTS */
    char index;      /* set by layerpush */
};

/* Draw context struct (os/s/ctxdraw.t), installed with os_setctx. */
struct C64OSDrawCtx {
    char *origin;        /* character buffer origin */
    char *color_origin;  /* color buffer origin */
    char buf_width;      /* buffer width in columns */
    char width;          /* 0 to 40 columns */
    char height;         /* 0 to 25 rows */
    unsigned offset_top;
    unsigned offset_left;
};

/* Base graphics context, os/s/gfx.t. Bitmap bytes are installed separately. */
struct C64OSGfxCtx {
    char mode;
    char *screen_colors;
    char *multi_colors;
    char border_background;
};

struct C64OSTimer {
    unsigned char time[3];
    unsigned char status;
    void *trigger;
    unsigned char value[3];
};

#ifdef __C64__
#define C64OS_CHECK_OFFSET(type, field, offset) \
    static_assert(offsetof(struct type, field) == (offset), #field)
C64OS_CHECK_OFFSET(C64OSLayer, draw, C64OS_SDK_SCREEN_SLDRAW);
C64OS_CHECK_OFFSET(C64OSLayer, mouse, C64OS_SDK_SCREEN_SLMOUS);
C64OS_CHECK_OFFSET(C64OSLayer, kcmd, C64OS_SDK_SCREEN_SLKCMD);
C64OS_CHECK_OFFSET(C64OSLayer, kprnt, C64OS_SDK_SCREEN_SLKPRT);
C64OS_CHECK_OFFSET(C64OSLayer, index, C64OS_SDK_SCREEN_SLINDX);
C64OS_CHECK_OFFSET(C64OSDrawCtx, origin, C64OS_SDK_CTXDRAW_D_ORIGIN);
C64OS_CHECK_OFFSET(C64OSDrawCtx, color_origin, C64OS_SDK_CTXDRAW_D_COLORO);
C64OS_CHECK_OFFSET(C64OSDrawCtx, buf_width, C64OS_SDK_CTXDRAW_D_BWIDTH);
C64OS_CHECK_OFFSET(C64OSDrawCtx, width, C64OS_SDK_CTXDRAW_D_WIDTH);
C64OS_CHECK_OFFSET(C64OSDrawCtx, height, C64OS_SDK_CTXDRAW_D_HEIGHT);
C64OS_CHECK_OFFSET(C64OSDrawCtx, offset_top, C64OS_SDK_CTXDRAW_D_OTOP);
C64OS_CHECK_OFFSET(C64OSDrawCtx, offset_left, C64OS_SDK_CTXDRAW_D_OLEFT);
C64OS_CHECK_OFFSET(C64OSGfxCtx, mode, C64OS_SDK_GFX_GVIDMODE);
C64OS_CHECK_OFFSET(C64OSGfxCtx, screen_colors, C64OS_SDK_GFX_GCOLHPTR);
C64OS_CHECK_OFFSET(C64OSGfxCtx, multi_colors, C64OS_SDK_GFX_GCOLMPTR);
C64OS_CHECK_OFFSET(C64OSGfxCtx, border_background, C64OS_SDK_GFX_GBGCOL);
C64OS_CHECK_OFFSET(C64OSTimer, time, C64OS_SDK_TIMERS_TTIME);
C64OS_CHECK_OFFSET(C64OSTimer, status, C64OS_SDK_TIMERS_TSTAT);
C64OS_CHECK_OFFSET(C64OSTimer, trigger, C64OS_SDK_TIMERS_TTRIG);
C64OS_CHECK_OFFSET(C64OSTimer, value, C64OS_SDK_TIMERS_TVALU);
#undef C64OS_CHECK_OFFSET
static_assert(sizeof(struct C64OSLayer) == C64OS_SDK_SCREEN_SLSIZE, "Layer SDK size mismatch");
static_assert(sizeof(struct C64OSDrawCtx) == C64OS_SDK_CTXDRAW_D_SIZE, "Draw context SDK size mismatch");
static_assert(sizeof(struct C64OSGfxCtx) == C64OS_SDK_GFX_GBMAPPTR, "Graphics context SDK size mismatch");
#endif

#define C64OS_GFX_HIRES C64OS_SDK_DT_IMG_VDM_HRBMP
#define C64OS_GFX_NEW C64OS_SDK_SERVICE_RNEWGFX
#define C64OS_GFX_FULLSCREEN C64OS_SDK_SERVICE_RENAGFX
#define C64OS_GFX_ACTIVE C64OS_SDK_SERVICE_RGRAPHIX
#define C64OS_HIMEM_BITMAP C64OS_SDK_SERVICE_HMEMBITM
#define C64OS_REDRAW_FLAGS (*(volatile char *)C64OS_SDK_SERVICE_REDRAWFLGS)
#define C64OS_HIMEM_USE (*(volatile char *)C64OS_SDK_SERVICE_HIMEMUSE)
#define C64OS_GFX_SPLIT (*(volatile char *)C64OS_SDK_SCREEN_SPLIT)

/* System compositing buffers (os/docs/memory.t) */
#define C64OS_SCRBUF ((char *)C64OS_SDK_IO_SCRBUF)
#define C64OS_COLBUF ((char *)C64OS_SDK_IO_COLBUF)
#define C64OS_SCREEN_COLS C64OS_SDK_SCREEN_SCREEN_COLS
#define C64OS_SCREEN_ROWS C64OS_SDK_SCREEN_SCREEN_ROWS

/* Standard carry-response routines in workspace memory (os/s/app.t) */
#define C64OS_RAW_RTS ((void *)C64OS_SDK_SERVICE_RAW_RTS)
#define C64OS_SEC_RTS ((void *)C64OS_SDK_SERVICE_SEC_RTS)
#define C64OS_CLC_RTS ((void *)C64OS_SDK_SERVICE_CLC_RTS)

/* Layer thunks provided by the runtime: put these into C64OSLayer fields.
 * c64os_draw_thunk enters C and calls c64os_draw(); c64os_kprnt_thunk
 * delivers printable keys to c64os_key(). */
extern void c64os_draw_thunk(void);
extern void c64os_kprnt_thunk(void);
extern void c64os_mouse_thunk(void);
extern void c64os_timer_thunk(void);

/* KERNAL call wrappers */
void os_layerpush(struct C64OSLayer *layer);
void os_markredraw(char layer_index);
void os_quitapp(void);
void os_setctx(const struct C64OSDrawCtx *ctx);
void os_setdprops(char flags, char color);
void os_setlrc_row(unsigned row);
void os_setlrc_col(unsigned col);
void os_ctxclear(char fill);
void os_ctxdraw(char petscii);
/* Convenience: NUL-terminated PETSCII string via repeated ctxdraw. */
void os_ctxdraw_str(const char *petscii);
/* Printable key queue, for polling outside the kprnt notification. */
char os_readkprnt(bool *empty);
void os_deqkprnt(void);

/* Copy the compositing buffers to the visible screen immediately. Only
 * needed to show progress during long work inside one event; the OS
 * presents automatically at the end of each event-loop pass. */
void os_present(void);

/* gfx.lib acquisition catches OS load exceptions and reports failure.
 * On failure the application must display an error and/or call os_alert().
 * No C callback is made for MC_RFLG/MC_HMEM; poll the workspace flags.
 * Bitmap copy writes exactly 8000 bytes, preserving pointer sprites/vectors. */
bool os_gfx_load(void);
void os_gfx_unload(void);
void os_gfx_set(const struct C64OSGfxCtx *ctx);
void os_gfx_flags(char flags);
void os_gfx_bitmap(const char *bitmap);
void os_alert(void);
/* Deferred main-loop timer only: never set TREALTM on a C trigger.
 * False means the queue is full; the caller must report the failure.
 * Set TCANCEL in status to cancel before releasing the timer's storage. */
bool os_timequeue(struct C64OSTimer *timer);

/* Direct buffer drawing: writes the OS compositing buffers without any
 * KERNAL call or zero-page swap. Call only from the draw callback (the OS
 * banks I/O out there, so the color buffer at $D800 is writable RAM).
 * Output is unclipped; avoid row 0 (menu bar) and row 24 (status bar). */
char c64os_scrcode(char petscii);
/* Copy the 8 bytes of one OS font glyph (RAM under I/O) to dst. Safe from
 * any callback: banks all-RAM briefly with interrupts masked. */
void c64os_font_glyph(char *dst, char screencode);
void c64os_put_text(char row, char col, char color, const char *petscii);
void c64os_clear_text(char color, char petscii_fill);

/* Software stack bytes never used since launch (sentinel high-water mark). */
unsigned c64os_stack_free(void);

/* Application callbacks, implemented by the application. The runtime
 * calls them through the $0900 vector table and the screen layer. */
void c64os_init(void);      /* app initializer: push your layer here */
void c64os_willquit(void);  /* teardown: release what init acquired */
void c64os_draw(void);      /* layer draw notification */
void c64os_tick(void);      /* deferred timer notification */

/* Printable key notification (layer kprnt via c64os_kprnt_thunk).
 * Return true when handled; false propagates the event. */
bool c64os_key(char petscii);
/* Mouse coordinates are bitmap pixels; flags retain event type/modifiers. */
bool c64os_mouse(unsigned x, char y, char flags);

/* Message handler. cmd is the message command, x its argument.
 * Return the value for the accumulator (e.g. menu enquiry state) and
 * set *handled accordingly (true -> carry clear, handled). */
char c64os_msgcmd(char cmd, char x, bool *handled);

#endif
