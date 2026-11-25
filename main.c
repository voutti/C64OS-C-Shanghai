/* Six-symbol Shanghai: solvable deals and native C64 OS input. */
#include <string.h>
#include "c64os.h"
#include "game.h"

#define ACTION_QUIT   0x21
#define ACTION_BITMAP 0x42
#define ACTION_SPLIT  0x53
#define ACTION_NEXT   0x52
#define ACTION_CHOOSE 0x20
#define ACTION_RESTART 0x4e
#define ACTION_NEW    0x44
#define ACTION_UNDO   0x55
#define ACTION_HINT   0x48

static struct C64OSLayer layer = {
    (void *)c64os_draw_thunk,
    (void *)c64os_mouse_thunk,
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
static struct Game game;
static unsigned short deal_seed = 1;
static unsigned char selected = GAME_NONE;
static unsigned char cursor = GAME_NONE;
static unsigned char hint_first = GAME_NONE, hint_second = GAME_NONE;
static char clip_left, clip_right = 40, clip_top, clip_bottom = 200;
static const char *notice;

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
        if (y + row >= clip_top && y + row < clip_bottom) {
            char col = x >> 3;
            if (!shift) {
                if (col >= clip_left && col < clip_right)
                    bitmap[offset] = hi;
                if (col + 1 >= clip_left && col + 1 < clip_right)
                    bitmap[offset + 8] = lo;
            } else {
                if (col >= clip_left && col < clip_right)
                    bitmap[offset] = (bitmap[offset] & (0xff << (8 - shift))) |
                                     (hi >> shift);
                if (col + 1 >= clip_left && col + 1 < clip_right)
                    bitmap[offset + 8] = (hi << (8 - shift)) | (lo >> shift);
                if (col + 2 >= clip_left && col + 2 < clip_right)
                    bitmap[offset + 16] =
                        (bitmap[offset + 16] & (0xff >> shift)) | (lo << (8 - shift));
            }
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

static void draw_tiles(void)
{
    unsigned char i;
    for (i = 0; i < GAME_TILES; i++) {
        const struct GameTile *t = &game.tiles[i];
        if (!t->removed && (unsigned)t->x + 16 > (unsigned)clip_left * 8 &&
            t->x < (unsigned)clip_right * 8 &&
            t->y + 18 > clip_top && t->y < clip_bottom)
            tile(t->x, t->y, t->type,
                 i == selected || i == cursor || i == hint_first || i == hint_second);
    }
}

static void draw_status(void)
{
    char count[4];
    count[0] = 0x30 + game.remaining / 100;
    count[1] = 0x30 + (game.remaining / 10) % 10;
    count[2] = 0x30 + game.remaining % 10;
    count[3] = 0;
    bitmap_text(2, 3, p"LEFT:");
    bitmap_text(8, 3, count);
    bitmap_text(13, 3, p"                         ");
    bitmap_text(13, 3, notice);
}

static void render_bitmap(void)
{
    char x, y;
    clip_left = clip_top = 0;
    clip_right = 40;
    clip_bottom = 200;
    memset(bitmap, 0, sizeof(bitmap));
    bitmap_text(9, 1, p"SHANGHAI - SIX SYMBOLS");
    bitmap_text(3, 2, p"B TEXT S SPLIT N RESTART D NEW Q QUIT");
    bitmap_text(3, 23, p"R NEXT SPACE PICK U UNDO H HINT");
    draw_status();
    draw_tiles();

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
    const struct GameTile *t;
    unsigned rows[14];
    unsigned tx, offset;
    unsigned char index;
    char ty, row, shift;
    if (chosen == GAME_NONE)
        return;
    t = &game.tiles[chosen];
    tx = t->x;
    ty = t->y;
    for (row = 0; row < 14; row++)
        rows[row] = 0x7ffe;

    /* Higher tiles mask the selected face, including their stippled edges. */
    for (index = chosen + 1; index < GAME_TILES; index++) {
        unsigned cx, mask;
        char cy, first, last;
        if (game.tiles[index].removed)
            continue;
        cx = game.tiles[index].x;
        cy = game.tiles[index].y;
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

static void set_highlights(unsigned char next_cursor, unsigned char next_selected,
                           unsigned char next_first, unsigned char next_second)
{
    unsigned char i;
    for (i = 0; i < GAME_TILES; i++)
        if (((i == cursor || i == selected || i == hint_first || i == hint_second) !=
             (i == next_cursor || i == next_selected || i == next_first || i == next_second)) &&
            !game.tiles[i].removed)
            toggle_highlight(i);
    cursor = next_cursor;
    selected = next_selected;
    hint_first = next_first;
    hint_second = next_second;
}

static void move_highlights(unsigned char next_cursor, unsigned char next_selected)
{
    set_highlights(next_cursor, next_selected, GAME_NONE, GAME_NONE);
}

static void redraw_tile_area(unsigned char index)
{
    const struct GameTile *t = &game.tiles[index];
    char y;
    unsigned offset, width;
    clip_left = t->x >> 3;
    clip_right = (t->x + 23) >> 3;
    clip_top = t->y & 0xf8;
    clip_bottom = (t->y + 25) & 0xf8;
    offset = (unsigned)(clip_top >> 3) * 320 + (unsigned)clip_left * 8;
    width = (unsigned)(clip_right - clip_left) * 8;
    /* Each character row is contiguous in the C64 bitmap's cell layout. */
    for (y = clip_top; y < clip_bottom; y += 8) {
        memset(bitmap + offset, 0, width);
        offset += 320;
    }
    draw_tiles();
    clip_left = clip_top = 0;
    clip_right = 40;
    clip_bottom = 200;
}

static void choose_tile(unsigned char index)
{
    unsigned char first = selected;
    if (index == GAME_NONE)
        move_highlights(GAME_NONE, GAME_NONE);
    else if (!game_free(&game, index)) {
        notice = p"TILE IS BLOCKED";
    } else if (first == index) {
        move_highlights(GAME_NONE, GAME_NONE);
        notice = p"SELECTION CLEARED";
    } else if (first == GAME_NONE) {
        move_highlights(index, index);
        notice = p"CHOOSE MATCHING TILE";
    } else if (game.tiles[first].type != game.tiles[index].type) {
        move_highlights(index, first);
        notice = p"SYMBOLS DO NOT MATCH";
    } else if (game_remove(&game, first, index)) {
        move_highlights(GAME_NONE, GAME_NONE);
        redraw_tile_area(first);
        redraw_tile_area(index);
        notice = game.remaining == 0 ? p"YOU WIN! D NEW N RESTART" :
                 game_has_pair(&game) ? p"PAIR REMOVED" : p"NO PAIRS - U UNDO / D NEW";
    }
    draw_status();
    os_gfx_bitmap(bitmap);
}

static void undo_pair(void)
{
    unsigned char first, second;
    move_highlights(GAME_NONE, GAME_NONE);
    if (game_undo(&game, &first, &second)) {
        redraw_tile_area(first);
        redraw_tile_area(second);
        notice = p"PAIR RESTORED";
    } else
        notice = p"NOTHING TO UNDO";
    draw_status();
    os_gfx_bitmap(bitmap);
    os_markredraw(layer.index);
}

static void show_hint(void)
{
    unsigned char first, second;
    move_highlights(GAME_NONE, GAME_NONE);
    if (game_find_pair(&game, &first, &second)) {
        set_highlights(GAME_NONE, GAME_NONE, first, second);
        notice = p"HINT: MATCH THESE TILES";
    } else
        notice = game.remaining ? p"NO PAIRS - U UNDO / D NEW" : p"BOARD CLEARED";
    draw_status();
    os_gfx_bitmap(bitmap);
    os_markredraw(layer.index);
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
#ifdef __C64__
    deal_seed = ((unsigned)*(volatile unsigned char *)C64OS_SDK_SERVICE_JIFFYMI << 8) |
                *(volatile unsigned char *)C64OS_SDK_SERVICE_JIFFYLO;
#endif
    game_new(&game, deal_seed);
    notice = p"CLICK TWO FREE MATCHES";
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
    c64os_put_text(2, 3, C_WHITE, p"SHANGHAI - SIX SYMBOLS");
    c64os_put_text(4, 3, C_LGREY, p"320x200 hires / 16x16 tile faces");
    if (!available) {
        c64os_put_text(7, 3, C_LRED, p"Could not load gfx.lib (3 pages).");
        c64os_put_text(9, 3, C_LGREY, p"Check the OS library and free RAM.");
    } else {
        c64os_put_text(7, 3, C_LGREY, p"B - toggle fullscreen bitmap");
        c64os_put_text(9, 3, C_LGREY, p"S - toggle split screen");
        c64os_put_text(11, 3, C_LGREY, p"R - next free tile; SPACE - pick");
        c64os_put_text(13, 3, C_LGREY, p"Q - quit to File Manager");
        c64os_put_text(15, 3, C_LGREY, p"N - restart; D - new solvable deal");
        c64os_put_text(16, 3, C_LGREY, p"U - undo last pair; H - hint");
        c64os_put_text(17, 3, C_MGREY, p"Click two matching free tiles.");
        c64os_put_text(18, 3, C_MGREY, p"Free: uncovered, left OR right open.");
        c64os_put_text(20, 3, C_WHITE, notice);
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
        move_highlights(game_next(&game, cursor), selected);
        os_gfx_bitmap(bitmap);
        return true;
    case ACTION_CHOOSE:
    case 0x50:
    case 0x0d:
        choose_tile(cursor);
        return true;
    case ACTION_NEW:
        game_new(&game, ++deal_seed);
        break;
    case ACTION_RESTART:
        game_restart(&game);
        break;
    case ACTION_UNDO:
        undo_pair();
        return true;
    case ACTION_HINT:
        show_hint();
        return true;
    default:
        return false;
    }
    cursor = selected = GAME_NONE;
    hint_first = hint_second = GAME_NONE;
    notice = p"CLICK TWO FREE MATCHES";
    render_bitmap();
    os_gfx_bitmap(bitmap);
    os_markredraw(layer.index);
    return true;
}

bool c64os_mouse(unsigned x, char y, char flags)
{
    if (!available || !prepared || (C64OS_HIMEM_USE & C64OS_SDK_SERVICE_HMEMUTIL))
        return false;
    if (!(C64OS_REDRAW_FLAGS & C64OS_GFX_ACTIVE) &&
        (C64OS_GFX_SPLIT == 24 || y < (C64OS_GFX_SPLIT + 1) * 8))
        return false;
    if ((flags & 0x0f) != C64OS_SDK_INPUT_LCLICK)
        return false;
    choose_tile(game_hit(&game, x, y));
    return true;
}

char c64os_msgcmd(char cmd, char x, bool *handled)
{
    switch (cmd) {
    case MC_MENQ:
        *handled = true;
        if (x != ACTION_QUIT && (!available || !prepared))
            return MNU_DIS;
        if (x == ACTION_UNDO && !game.history_count)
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
