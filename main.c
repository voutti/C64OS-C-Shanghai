/* Phase one: hires bitmap graphics and compact, layered tile samples. */
#include <string.h>
#include "c64os.h"

#define ACTION_QUIT   0x21
#define ACTION_BITMAP 0x42
#define ACTION_SPLIT  0x53
#define ACTION_NEXT   0x52

static struct C64OSLayer layer = {
    (void *)c64os_draw_thunk,
    C64OS_SEC_RTS,
    C64OS_SEC_RTS,
    (void *)c64os_kprnt_thunk,
    0
};

static char bitmap[8000];
static char colors[1000];
static char font[768];
static struct C64OSGfxCtx gfx = {
    C64OS_GFX_HIRES, colors, 0, C_BLACK
};
static bool available;
static bool prepared;
static char selected;
static const char widths[] = {12, 8, 4, 2};
static const char heights[] = {8, 4, 3, 2};
static const char left[] = {32, 74, 116, 138};
static const char top[] = {38, 70, 76, 80};

/* Original 8x8 symbols, centered inside 16x16 tile faces. */
static const char symbols[6][8] = {
    {0x00, 0x18, 0x3c, 0x3c, 0x3c, 0x18, 0x00, 0x00},
    {0x66, 0x66, 0x00, 0x00, 0x00, 0x66, 0x66, 0x00},
    {0x66, 0x66, 0x00, 0x18, 0x18, 0x00, 0x66, 0x66},
    {0x24, 0x7e, 0x24, 0x24, 0x7e, 0x24, 0x24, 0x00},
    {0x7e, 0x18, 0x7e, 0x5a, 0x7e, 0x18, 0x7e, 0x00},
    {0x18, 0x7e, 0x42, 0x7e, 0x18, 0x3c, 0x5a, 0x00}
};

static unsigned pixel_offset(unsigned x, char y)
{
    return (unsigned)(y >> 3) * 320 + (x >> 3) * 8 + (y & 7);
}

static void tile(unsigned x, char y, char type, bool highlight)
{
    char shift = x & 7;
    char row;
    unsigned offset = pixel_offset(x, y);

    for (row = 0; row < 18; row++) {
        unsigned bits;
        char hi, lo;

        if (row >= 16)
            bits = 0x5555;
        else if (row == 0 || row == 15)
            bits = 0;
        else {
            bits = 0x7ffe;
            if (row >= 4 && row < 12)
                bits ^= (unsigned)symbols[type][row - 4] << 4;
            if (highlight)
                bits ^= 0x7ffe;
        }
        hi = bits >> 8;
        lo = bits;
        if (!shift) {
            bitmap[offset] = hi;
            bitmap[offset + 8] = lo;
        } else {
            bitmap[offset] = (bitmap[offset] & (0xff << (8 - shift))) |
                             (hi >> shift);
            bitmap[offset + 8] = (hi << (8 - shift)) | (lo >> shift);
            bitmap[offset + 16] =
                (bitmap[offset + 16] & (0xff >> shift)) | (lo << (8 - shift));
        }
        if (((y + row) & 7) == 7)
            offset += 313;
        else
            offset++;
    }
}

static void bitmap_text(char col, char row, const char *text)
{
    unsigned offset = (unsigned)row * 320 + (unsigned)col * 8;
    while (*text) {
        char code = c64os_scrcode(*text++);
        memcpy(bitmap + offset, font + (unsigned)code * 8, 8);
        offset += 8;
    }
}

static void render_bitmap(void)
{
    char z, x, y, index = 0;

    memset(bitmap, 0, sizeof(bitmap));
    bitmap_text(9, 1, p"C64 OS BITMAP TEST");
    bitmap_text(3, 23, p"B TEXT  S SPLIT  R SELECT  Q QUIT");

    /* The 96+32+12+4 faces deliberately cross 8x8 color-cell boundaries. */
    for (z = 0; z < 4; z++)
        for (y = 0; y < heights[z]; y++)
            for (x = 0; x < widths[z]; x++) {
                tile(left[z] + (unsigned)x * 18, top[z] + y * 18,
                     index % 6, index == selected);
                index++;
            }

    /* Six isolated faces remain visible beside the stacked board. */
    for (y = 0; y < 6; y++)
        tile(280, 40 + y * 22, y, selected % 6 == y);

    /* Single-pixel outer frame exposes clipping and bitmap addressing errors. */
    for (y = 0; y < 200; y++) {
        bitmap[pixel_offset(0, y)] |= 0x80;
        bitmap[pixel_offset(319, y)] |= 1;
    }
    for (x = 0; x < 40; x++) {
        bitmap[(unsigned)x * 8] = 0xff;
        bitmap[7680 + (unsigned)x * 8 + 7] = 0xff;
    }
}

static void toggle_highlight(char chosen)
{
    unsigned rows[14];
    unsigned tx, offset;
    char ty, z = 0, index = chosen, x, y, row, shift;

    while (index >= widths[z] * heights[z]) {
        index -= widths[z] * heights[z];
        z++;
    }
    tx = left[z] + (unsigned)(index % widths[z]) * 18;
    ty = top[z] + (index / widths[z]) * 18;
    for (row = 0; row < 14; row++)
        rows[row] = 0x7ffe;

    /* Higher tiles mask the selected face, including their stippled edges. */
    index = 0;
    for (z = 0; z < 4; z++)
        for (y = 0; y < heights[z]; y++)
            for (x = 0; x < widths[z]; x++, index++) {
                unsigned cx, mask;
                char cy, first, last;
                if (index <= chosen)
                    continue;
                cx = left[z] + (unsigned)x * 18;
                cy = top[z] + y * 18;
                if (cx >= tx + 15 || cx + 16 <= tx + 1 ||
                    cy >= ty + 15 || cy + 18 <= ty + 1)
                    continue;
                mask = (0xffffu >> (cx > tx ? cx - tx : 0)) &
                       (0xffffu << (cx < tx ? tx - cx : 0));
                first = cy > ty + 1 ? cy - ty : 1;
                last = cy + 18 < ty + 15 ? cy + 18 - ty : 15;
                for (row = first; row < last; row++)
                    rows[row - 1] &= ~mask;
            }

    shift = tx & 7;
    offset = pixel_offset(tx, ty + 1);
    for (row = 0; row < 14; row++) {
        char hi = rows[row] >> 8, lo = rows[row];
        bitmap[offset] ^= hi >> shift;
        if (shift) {
            bitmap[offset + 8] ^= (hi << (8 - shift)) | (lo >> shift);
            bitmap[offset + 16] ^= lo << (8 - shift);
        } else
            bitmap[offset + 8] ^= lo;
        offset += ((ty + row + 1) & 7) == 7 ? 313 : 1;
    }
}

static void install_bitmap(void)
{
    os_gfx_set(&gfx);
    os_gfx_bitmap(bitmap);
}

static void fullscreen(void)
{
    if (!(C64OS_HIMEM_USE & C64OS_HIMEM_BITMAP))
        install_bitmap();
    C64OS_GFX_SPLIT = 24;
    os_gfx_flags(C64OS_REDRAW_FLAGS ^ C64OS_GFX_FULLSCREEN);
    os_markredraw(layer.index);
}

static void split_screen(void)
{
    if (!(C64OS_HIMEM_USE & C64OS_HIMEM_BITMAP))
        install_bitmap();
    os_gfx_flags(C64OS_REDRAW_FLAGS & ~C64OS_GFX_FULLSCREEN);
    C64OS_GFX_SPLIT = C64OS_GFX_SPLIT == 5 ? 24 : 5;
    os_markredraw(layer.index);
}

void c64os_init(void)
{
    os_layerpush(&layer);
    available = os_gfx_load();
    if (!available)
        os_alert();
}

void c64os_willquit(void)
{
    os_gfx_unload();
}

void c64os_draw(void)
{
    if (available && !prepared) {
        /* Draw notifications run with I/O hidden: read the actual OS font. */
        memcpy(font, (const char *)0xd000, sizeof(font));
        memset(colors, (C_WHITE << 4) | C_BLACK, sizeof(colors));
        render_bitmap();
        prepared = true;
        install_bitmap();
    } else if (available && C64OS_HIMEM_USE == 0) {
        install_bitmap();
    }

    c64os_clear_text(C_LGREY, ' ');
    c64os_put_text(2, 3, C_WHITE, p"SHANGHAI - BITMAP PROTOTYPE");
    c64os_put_text(4, 3, C_LGREY, p"320x200 hires / 16x16 tile faces");
    if (!available) {
        c64os_put_text(7, 3, C_LRED, p"Could not load gfx.lib (3 pages).");
        c64os_put_text(9, 3, C_LGREY, p"Check the OS library and free RAM.");
    } else {
        c64os_put_text(7, 3, C_LGREY, p"B - toggle fullscreen bitmap");
        c64os_put_text(9, 3, C_LGREY, p"S - toggle split screen");
        c64os_put_text(11, 3, C_LGREY, p"R - change selection");
        c64os_put_text(13, 3, C_LGREY, p"Q - quit to File Manager");
        c64os_put_text(16, 3, C_MGREY, p"144 demo tiles, not a playable deal.");
        c64os_put_text(18, 3, C_MGREY, p"Open a Utility, then close it:");
        c64os_put_text(19, 3, C_MGREY, p"the bitmap should be restored.");
    }
}

bool c64os_key(char petscii)
{
    if (petscii == 0x51) {
        os_quitapp();
        return true;
    }
    if (!available || !prepared)
        return false;
    switch (petscii) {
    case ACTION_BITMAP:
        fullscreen();
        return true;
    case ACTION_SPLIT:
        split_screen();
        return true;
    case ACTION_NEXT:
        toggle_highlight(selected);
        tile(280, 40 + (selected % 6) * 22, selected % 6, false);
        selected = selected == 143 ? 0 : selected + 1;
        toggle_highlight(selected);
        tile(280, 40 + (selected % 6) * 22, selected % 6, true);
        os_gfx_bitmap(bitmap);
        return true;
    }
    return false;
}

char c64os_msgcmd(char cmd, char x, bool *handled)
{
    switch (cmd) {
    case MC_MENQ:
        *handled = true;
        if (x != ACTION_QUIT && (!available || !prepared))
            return MNU_DIS;
        if ((x == ACTION_BITMAP &&
             (C64OS_REDRAW_FLAGS & C64OS_GFX_FULLSCREEN)) ||
            (x == ACTION_SPLIT && C64OS_GFX_SPLIT != 24))
            return MNU_SEL;
        return MNU_ENABLED;
    case MC_MNU:
        if (x == ACTION_QUIT) {
            *handled = true;
            os_quitapp();
        } else
            *handled = c64os_key(x);
        break;
    }
    return 0;
}
