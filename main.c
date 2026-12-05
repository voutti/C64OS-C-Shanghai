/* Shanghai: full Mahjong tileset, solvable deals and native C64 OS input. */
#include <string.h>
#include "c64os.h"
#include "game.h"
#include "tiles.h"

#define ACTION_QUIT   0x21
#define ACTION_BITMAP 0x42
#define ACTION_SPLIT  0x53
#define ACTION_NEXT   0x52
#define ACTION_CHOOSE 0x20
#define ACTION_RESTART 0x4e
#define ACTION_NEW    0x44
#define ACTION_UNDO   0x55
#define ACTION_HINT   0x48
#define ACTION_TURTLE 0x54
#define ACTION_PYRAMID 0x59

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
static unsigned char layout = GAME_TURTLE;
static unsigned char selected = GAME_NONE;
static unsigned char cursor = GAME_NONE;
static unsigned char hint_first = GAME_NONE, hint_second = GAME_NONE;
static char clip_left, clip_right = 40, clip_top, clip_bottom = 200;
static const char *notice;

static unsigned pixel_offset(unsigned x, char y)
{
    return (unsigned)(y >> 3) * 320 + (x >> 3) * 8 + (y & 7);
}

static void blit_row(unsigned offset, char col, char shift,
                     const unsigned char *pixels, bool xor_pixels)
{
    unsigned char carry = 0, carry_mask = 0;
    char i;
    for (i = 0; i < 3; i++) {
        unsigned char source_mask = i == 2 ? 0xfc : 0xff;
        unsigned char bits = carry | (pixels[i] >> shift);
        unsigned char mask = carry_mask | (source_mask >> shift);
        if (col + i >= clip_left && col + i < clip_right) {
            if (xor_pixels)
                bitmap[offset] ^= bits;
            else
                bitmap[offset] = (bitmap[offset] & ~mask) | bits;
        }
        carry = pixels[i] << (8 - shift);
        carry_mask = source_mask << (8 - shift);
        offset += 8;
    }
    if (carry_mask && col + 3 >= clip_left && col + 3 < clip_right) {
        if (xor_pixels)
            bitmap[offset] ^= carry;
        else
            bitmap[offset] = (bitmap[offset] & ~carry_mask) | carry;
    }
}

static char exposed_corners(unsigned char index)
{
    const struct GameTile *t = &game.tiles[index];
    unsigned char i;
    char corners = 15; /* Top-left, top-right, bottom-left, bottom-right bits. */
    for (i = game_neighbor_start(&game, index); i < GAME_TILES; i++) {
        const struct GameTile *other = &game.tiles[i];
        if (other->z != t->z || other->y > t->y + GAME_PITCH_Y)
            break;
        if (other->removed)
            continue;
        if (other->y < t->y + GAME_PITCH_Y && t->y < other->y + GAME_PITCH_Y) {
            if (other->x + GAME_PITCH_X == t->x) {
                if (other->y <= t->y)
                    corners &= ~1;
                if (other->y >= t->y)
                    corners &= ~4;
            }
            if (t->x + GAME_PITCH_X == other->x) {
                if (other->y <= t->y)
                    corners &= ~2;
                if (other->y >= t->y)
                    corners &= ~8;
            }
        }
        if (other->x == t->x) {
            if ((unsigned)other->y + GAME_PITCH_Y == t->y)
                corners &= ~3;
            if ((unsigned)t->y + GAME_PITCH_Y == other->y)
                corners &= ~12;
        }
    }
    return corners;
}

static void trim_corners(unsigned char *pixels, char row, char corners)
{
    char ends = row == 1 ? corners & 3 :
                row == GAME_FACE_HEIGHT - 2 ? corners >> 2 : 0;
    if (ends & 1)
        pixels[0] &= 0xbf;
    if (ends & 2)
        pixels[2] &= 0xdf;
}

static void tile(unsigned x, char y, char type, bool highlight, char corners)
{
    char shift = x & 7, col = x >> 3, row;
    unsigned offset = pixel_offset(x, y);
    for (row = 0; row < GAME_DRAW_HEIGHT; row++) {
        unsigned char pixels[3] = {0, 0, 0};
        if (row == GAME_FACE_HEIGHT) {
            pixels[0] = 0x3f;
            pixels[1] = 0xff;
            pixels[2] = 0xf8;
        } else if (row > 0 && row < GAME_FACE_HEIGHT - 1) {
            const unsigned char *ink = tile_faces[(unsigned char)type][row - 1];
            pixels[0] = ink[0] >> 1;
            pixels[1] = (ink[0] << 7) | (ink[1] >> 1);
            pixels[2] = (ink[1] << 7) | (ink[2] >> 1);
            if (!highlight) {
                pixels[0] ^= 0x7f;
                pixels[1] ^= 0xff;
                pixels[2] ^= 0xe0;
            }
        }
        trim_corners(pixels, row, corners);
        if (row > 1 && row < GAME_FACE_HEIGHT)
            pixels[2] |= 0x08;
        if (y + row >= clip_top && y + row < clip_bottom)
            blit_row(offset, col, shift, pixels, false);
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
        if (!t->removed && (unsigned)t->x + GAME_DRAW_WIDTH > (unsigned)clip_left * 8 &&
            t->x < (unsigned)clip_right * 8 &&
            t->y + GAME_DRAW_HEIGHT > clip_top && t->y < clip_bottom)
            tile(t->x, t->y, t->type,
                 i == selected || i == cursor || i == hint_first || i == hint_second,
                 exposed_corners(i));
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
    bitmap_text(9, 1, p"SHANGHAI - MAHJONG");
    bitmap_text(1, 2, p"B TEXT S SPLIT N RESTART D NEW Q QUIT");
    bitmap_text(3, 24, p"R NEXT SPACE PICK U UNDO H HINT");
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
    unsigned long rows[GAME_FACE_HEIGHT - 2];
    unsigned tx, offset;
    unsigned char index;
    char ty, row, shift, corners;
    if (chosen == GAME_NONE)
        return;
    t = &game.tiles[chosen];
    tx = t->x;
    ty = t->y;
    corners = exposed_corners(chosen);
    for (row = 0; row < GAME_FACE_HEIGHT - 2; row++)
        rows[row] = 0x7fffe0UL;

    /* Higher tiles mask the selected face, including their bottom/right edges. */
    for (index = chosen + 1; index < GAME_TILES; index++) {
        unsigned cx;
        unsigned long mask;
        char cy, first, last;
        if (game.tiles[index].removed)
            continue;
        cx = game.tiles[index].x;
        cy = game.tiles[index].y;
        if (cx >= tx + GAME_FACE_WIDTH - 1 || cx + GAME_DRAW_WIDTH <= tx + 1 ||
            cy >= ty + GAME_FACE_HEIGHT - 1 || cy + GAME_DRAW_HEIGHT <= ty + 1)
            continue;
        mask = 0xffffffUL;
        if (cx > tx)
            mask >>= cx - tx;
        if (cx + GAME_DRAW_WIDTH < tx + 24)
            mask &= 0xffffffUL << (tx + 24 - cx - GAME_DRAW_WIDTH);
        first = cy > ty + 1 ? cy - ty : 1;
        last = cy + GAME_DRAW_HEIGHT < ty + GAME_FACE_HEIGHT - 1 ?
               cy + GAME_DRAW_HEIGHT - ty : GAME_FACE_HEIGHT - 1;
        for (row = first; row < last; row++)
            rows[row - 1] &= ~mask;
    }

    shift = tx & 7;
    offset = pixel_offset(tx, ty + 1);
    for (row = 0; row < GAME_FACE_HEIGHT - 2; row++) {
        unsigned char pixels[3];
        pixels[0] = rows[row] >> 16;
        pixels[1] = rows[row] >> 8;
        pixels[2] = rows[row];
        trim_corners(pixels, row + 1, corners);
        blit_row(offset, tx >> 3, shift, pixels, true);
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
    /* Include adjacent rims and rounded corners, even at unaligned origins. */
    clip_left = t->x > 1 ? (t->x - 2) >> 3 : 0;
    clip_right = (t->x + GAME_DRAW_WIDTH + 9) >> 3;
    clip_top = t->y > 1 ? (t->y - 2) & 0xf8 : 0;
    clip_bottom = (t->y + GAME_DRAW_HEIGHT + 9) & 0xf8;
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
    } else if (!game_match(game.tiles[first].type, game.tiles[index].type)) {
        move_highlights(index, first);
        notice = p"TILES DO NOT MATCH";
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
    layout = GAME_TURTLE;
    game_new(&game, deal_seed, layout);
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
    c64os_put_text(2, 3, C_WHITE, p"SHANGHAI - MAHJONG");
    c64os_put_text(4, 3, C_LGREY, p"144 tiles / 42 faces / 320x200 hires");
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
        c64os_put_text(22, 3, C_LGREY,
                       layout == GAME_TURTLE ? p"Layout: Turtle (menu to change)" :
                                               p"Layout: Pyramid (menu to change)");
        c64os_put_text(17, 3, C_MGREY, p"Click two matching free tiles.");
        c64os_put_text(18, 3, C_MGREY, p"Free: uncovered, left OR right open.");
        c64os_put_text(19, 3, C_MGREY, p"Any flowers match; any seasons match.");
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
        game_new(&game, ++deal_seed, layout);
        break;
    case ACTION_TURTLE:
    case ACTION_PYRAMID:
        layout = petscii == ACTION_TURTLE ? GAME_TURTLE : GAME_PYRAMID;
        game_new(&game, ++deal_seed, layout);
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
        if ((x == ACTION_TURTLE && layout == GAME_TURTLE) ||
            (x == ACTION_PYRAMID && layout == GAME_PYRAMID))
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
