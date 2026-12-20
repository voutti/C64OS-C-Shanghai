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

/* The board is drawn straight into the hires bitmap at $E000, in RAM under
 * the KERNAL ROM. There is no 8000-byte copy in the application: that copy
 * took 31 pages, and without them the Utilities window (and other larger
 * Utilities) ran out of pages and jammed the machine. A Utility loads its
 * code at $E000 and wipes the board; it is redrawn from the game state when
 * the bitmap owns $E000 again. Writes always reach the RAM; reads need the
 * ROM switched out (rom_out/rom_in). The tests point SHANGHAI_BITMAP at an
 * ordinary array. */
#ifndef SHANGHAI_BITMAP
#define SHANGHAI_BITMAP ((char *)0xe000)
#define SHANGHAI_BITMAP_UNDER_ROM
#endif
#define bitmap SHANGHAI_BITMAP
#define BITMAP_SIZE 8000
static char colors[1000];
static bool drawn;           /* $E000 shows the current board */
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
static const char no_pairs[] = p"NO PAIRS - U UNDO / D NEW";
static const char ready[] = p"CLICK TWO FREE MATCHES";

/* Scoring (README "Scoring"): pairs, speed and clearing earn points; hints
 * and undo cost them. */
static unsigned score;
static unsigned pair_time;   /* jiffy clock, low 16 bits, at the last pair */
static unsigned deal_time;   /* jiffy clock / 256 (4.3 s units) at the deal */
static bool cleared;         /* clear bonus already given for this deal */

/**
 * @brief Read 16 bits of the jiffy clock.
 *
 * Host tests have no clock; SHANGHAI_NO_CLOCK stops it in the
 * Oscar64-emulated tests too, so their scores are deterministic.
 *
 * @param high false for the low 16 bits (jiffies), true for the middle
 *             16 bits (units of 256 jiffies, about 4.3 s).
 * @return The clock value, or 0 when there is no clock.
 */
static unsigned clock16(bool high)
{
#if defined(__C64__) && !defined(SHANGHAI_NO_CLOCK)
    volatile unsigned char *c =
        (volatile unsigned char *)C64OS_SDK_SERVICE_JIFFYMI - high;
    return (unsigned)c[0] << 8 | c[1];
#else
    return 0;
#endif
}

/**
 * @brief Start scoring a new deal or restart from zero.
 *
 * Clears the score and the clear-bonus flag and restarts the pair and deal
 * timers from the current clock.
 */
static void reset_score(void)
{
    score = 0;
    cleared = false;
    pair_time = clock16(false);
    deal_time = clock16(true);
}

/**
 * @brief Subtract a penalty from the score, stopping at zero.
 *
 * @param points Points to take away (hint or undo cost).
 */
static void lose_points(unsigned points)
{
    score = score > points ? score - points : 0;
}

/**
 * @brief Award points for the pair just removed.
 *
 * 10 points a pair, plus up to 20 for speed: one less per second (64
 * jiffies) since the previous pair. Clearing the board adds 1000, plus 3600
 * less about a point a second played; once per deal, so undoing the last
 * pair and clearing again earns nothing more.
 *
 * @note Call after game_remove(), so game.remaining is already updated.
 */
static void score_pair(void)
{
    unsigned now = clock16(false), seconds = (now - pair_time) >> 6;
    pair_time = now;
    score += seconds < 20 ? 30 - seconds : 10;
    if (!game.remaining && !cleared) {
        unsigned played = clock16(true) - deal_time;
        cleared = true;
        score += 1000 + (played < 900 ? 3600 - played * 4 : 0);
    }
}

/**
 * @brief Tell whether the hires bitmap currently owns $E000.
 *
 * Draw at $E000 only while the bitmap owns high memory. A Utility loads its
 * code there (himemuse is also 0 while it is still loading); never touch it.
 *
 * @return true if the bitmap flag is set and no Utility uses high memory.
 */
static bool own_bitmap(void)
{
    return (C64OS_HIMEM_USE & (C64OS_HIMEM_BITMAP | C64OS_SDK_SERVICE_HMEMUTIL)) ==
           C64OS_HIMEM_BITMAP;
}

/**
 * @brief Tell whether a partial update may be drawn onto the board.
 *
 * Partial updates go only onto a board that is still on screen. Otherwise
 * they are skipped, and upload_bitmap() or c64os_draw() redraws it all.
 * Clears drawn when the bitmap has lost $E000.
 *
 * @return true if $E000 holds the current board.
 */
static bool can_draw(void)
{
    if (!own_bitmap())
        drawn = false;
    return drawn;
}

#ifdef SHANGHAI_BITMAP_UNDER_ROM
/* The processor port and status flags rom_out() saves for rom_in(). */
static char saved_port, saved_flags;

/**
 * @brief Switch the KERNAL ROM out so $E000 reads return the bitmap.
 *
 * Saves the processor status and the $01 port, disables interrupts and maps
 * RAM at $E000 (I/O stays in). Interrupts stay off until rom_in() (at most
 * one tile); the caller's I flag is restored then. Only application code
 * runs in between.
 *
 * @note Without SHANGHAI_BITMAP_UNDER_ROM (tests) this is a no-op macro.
 */
static void rom_out(void)
{
    __asm volatile {
        php
        pla
        sta saved_flags
        sei
        lda $01
        sta saved_port
        and #$f8
        ora #$05
        sta $01
    }
}

/**
 * @brief Undo rom_out(): restore the $01 port and the caller's I flag.
 *
 * @note Without SHANGHAI_BITMAP_UNDER_ROM (tests) this is a no-op macro.
 */
static void rom_in(void)
{
    __asm volatile {
        lda saved_port
        sta $01
        lda saved_flags
        pha
        plp
    }
}
#else
#define rom_out() ((void)0)
#define rom_in() ((void)0)
#endif

static void render_bitmap(void);

/**
 * @brief Redraw the board if it was lost and $E000 is available again.
 *
 * Called at the end of every action: if the board was lost (a Utility used
 * $E000) and the bitmap owns $E000 again, redraw it from the game state.
 */
static void upload_bitmap(void)
{
    if (!drawn && own_bitmap())
        render_bitmap();
}

/**
 * @brief Byte offset of a pixel in the C64 hires bitmap's cell layout.
 *
 * @param x Pixel column, 0-319.
 * @param y Pixel line, 0-199.
 * @return Offset from the bitmap (or canvas) start of the byte holding the
 *         pixel; the bit within it is not computed.
 */
static unsigned pixel_offset(unsigned x, char y)
{
    return (unsigned)(y >> 3) * 320 + (x >> 3) * 8 + (y & 7);
}

/* Where drawing goes: the screen bitmap, or the strip redraw_tile_area()
 * composes a removal in before copying it to the screen in one go. */
static char *canvas = SHANGHAI_BITMAP;

/* A tile row is 22 pixels (3 source bytes, the last one's low 2 bits unused)
 * at any x, so it lands in up to 4 bitmap bytes, 8 apart. blit_setup() does
 * the per-tile work once (shift, column clipping, masks); blit() writes one
 * row. Shifting right by 5-7 is done as a left shift by 3-1 of the bytes
 * moved one place on, so no row shifts by more than 4. */
static unsigned char bl_bits[4], bl_mask[4];
static char bl_count, bl_left, bl_xor, bl_enable, bl_work;
static char *bl_addr;

/* $FFFFFC00 >> shift: the bitmap bits one row replaces (masked mode). */
static const unsigned char shift_masks[8][4] = {
    {0xff, 0xff, 0xfc, 0x00}, {0x7f, 0xff, 0xfe, 0x00},
    {0x3f, 0xff, 0xff, 0x00}, {0x1f, 0xff, 0xff, 0x80},
    {0x0f, 0xff, 0xff, 0xc0}, {0x07, 0xff, 0xff, 0xe0},
    {0x03, 0xff, 0xff, 0xf0}, {0x01, 0xff, 0xff, 0xf8}
};

/**
 * @brief Prepare blit() for the rows of one tile drawn at column x.
 *
 * Sets bl_left/bl_count (shift direction and distance), bl_mask (the bits
 * a row replaces) and bl_enable (which of the 4 bytes exist and lie inside
 * clip_left..clip_right).
 *
 * @param x Pixel column of the tile's left edge.
 * @param xor_pixels true to XOR rows into the bitmap (highlight toggling),
 *                   false to replace the masked bits.
 */
static void blit_setup(unsigned x, bool xor_pixels)
{
    char shift = x & 7, col = x >> 3, i;
    bl_left = shift > 4;
    bl_count = bl_left ? 8 - shift : shift;
    bl_xor = xor_pixels;
    bl_enable = 0;
    for (i = 4; i-- > 0;) {
        bl_mask[i] = shift_masks[shift][i];
        bl_enable <<= 1;
        /* The fourth byte only exists when bits are shifted into it. */
        if (bl_mask[i] && col + i >= clip_left && col + i < clip_right)
            bl_enable |= 1;
    }
}

#ifdef __C64__
/**
 * @brief Write one prepared tile row into the bitmap (6502 version of the
 *        host loop in blit()).
 *
 * Shifts bl_bits, then writes each enabled byte at bl_addr + 0/8/16/24:
 * (old & ~mask) | bits, or old ^ bits. Self-modifying absolute addressing:
 * no zero page is used.
 *
 * @note Inputs: bl_bits[4] (row pixels, unshifted), bl_count (shift
 *       distance, 0-4), bl_left (nonzero: shift left, else right),
 *       bl_mask[4] (bits replaced in masked mode), bl_xor (nonzero: XOR
 *       mode), bl_enable (bit i set: write byte i) and bl_addr (first
 *       destination byte). Outputs: the bitmap bytes; bl_bits is left
 *       shifted and bl_work is used as scratch. Clobbers A, X, Y.
 */
__asm blit_asm
{
    lda bl_enable
    sta bl_work
    ldx bl_count
    beq l_ready
    lda bl_left
    bne l_left
l_right:
    lsr bl_bits
    ror bl_bits + 1
    ror bl_bits + 2
    ror bl_bits + 3
    dex
    bne l_right
    beq l_ready
l_left:
    asl bl_bits + 3
    rol bl_bits + 2
    rol bl_bits + 1
    rol bl_bits
    dex
    bne l_left
l_ready:
    lda bl_addr
    sta l_rd + 1
    sta l_rx + 1
    sta l_wr + 1
    lda bl_addr + 1
    sta l_rd + 2
    sta l_rx + 2
    sta l_wr + 2
    ldx #0
    ldy #0
l_byte:
    lsr bl_work
    bcc l_next
    lda bl_xor
    bne l_xor
    lda bl_mask, x
    eor #$ff
l_rd:
    and $ffff, y
    ora bl_bits, x
    jmp l_wr
l_xor:
    lda bl_bits, x
l_rx:
    eor $ffff, y
l_wr:
    sta $ffff, y
l_next:
    tya
    clc
    adc #8
    tay
    inx
    cpx #4
    bne l_byte
    rts
}
#endif

/**
 * @brief Write one 22-pixel tile row using the state set by blit_setup().
 *
 * On the C64 this calls blit_asm; elsewhere an equivalent C loop runs.
 *
 * @param addr Bitmap byte of the row's leftmost cell (the row's pixel line).
 * @param p0 First 8 pixels of the row, MSB leftmost.
 * @param p1 Next 8 pixels.
 * @param p2 Last 6 pixels in the high bits; the low 2 bits are unused.
 */
static void blit(char *addr, unsigned char p0, unsigned char p1, unsigned char p2)
{
    if (bl_left) {
        bl_bits[0] = 0;
        bl_bits[1] = p0;
        bl_bits[2] = p1;
        bl_bits[3] = p2;
    } else {
        bl_bits[0] = p0;
        bl_bits[1] = p1;
        bl_bits[2] = p2;
        bl_bits[3] = 0;
    }
    bl_addr = addr;
#ifdef __C64__
    __asm volatile { jsr blit_asm }
#else
    {
        unsigned char *b = bl_bits, en = bl_enable, i;
        for (i = bl_count; i; i--) {
            if (bl_left) {
                b[0] = b[0] << 1 | b[1] >> 7;
                b[1] = b[1] << 1 | b[2] >> 7;
                b[2] = b[2] << 1 | b[3] >> 7;
                b[3] <<= 1;
            } else {
                b[3] = b[3] >> 1 | b[2] << 7;
                b[2] = b[2] >> 1 | b[1] << 7;
                b[1] = b[1] >> 1 | b[0] << 7;
                b[0] >>= 1;
            }
        }
        for (i = 0; i < 4; i++, en >>= 1)
            if (en & 1) {
                char *dst = addr + i * 8;   /* not "p": the tests #define p */
                *dst = bl_xor ? *dst ^ b[i] : (*dst & ~bl_mask[i]) | b[i];
            }
    }
#endif
}

/**
 * @brief Find which corners of a tile no same-layer neighbour covers.
 *
 * Exposed corners are drawn rounded. Scans forward from start until the
 * tiles leave the tile's layer or lie below it.
 *
 * @param index The tile to examine.
 * @param start The first tile that can touch this one, as
 *              game_neighbor_start() returns; draw_tiles() keeps it up to
 *              date instead of searching back.
 * @return Exposed-corner bits: 1 top-left, 2 top-right, 4 bottom-left,
 *         8 bottom-right.
 */
static char corners_from(unsigned char index, unsigned char start)
{
    const struct GameTile *t = &game.tiles[index];
    const struct GameTile *other = &game.tiles[start];
    const struct GameTile *end = &game.tiles[GAME_TILES];
    /* The tile's fields in locals, byte-sized where they fit: this runs for
     * every tile of every full redraw. y + pitch stays below 256. */
    unsigned tx = t->x, left_x = tx - GAME_PITCH_X, right_x = tx + GAME_PITCH_X;
    unsigned char ty = t->y, tz = t->z, below = ty + GAME_PITCH_Y;
    /* Collect covered corners and invert once at the end. Oscar64 (1.32.273
     * and newer builds) dropped an earlier "corners &= ~3" when a later loop
     * iteration cleared other bits, leaving top-right rounded under a tile. */
    char covered = 0; /* Top-left, top-right, bottom-left, bottom-right bits. */
    for (; other < end; other++) {
        unsigned char oy = other->y;
        unsigned ox;
        if (other->z != tz || oy > below)
            break;
        if (other->removed)
            continue;
        ox = other->x;
        if (ox == tx) {
            /* Directly above or below; a side neighbour never has this x. */
            if ((unsigned char)(oy + GAME_PITCH_Y) == ty)
                covered |= 3;
            if (oy == below)
                covered |= 12;
            continue;
        }
        if (oy < below && ty < (unsigned char)(oy + GAME_PITCH_Y)) {
            if (ox == left_x) {
                if (oy <= ty)
                    covered |= 1;
                if (oy >= ty)
                    covered |= 4;
            } else if (ox == right_x) {
                if (oy <= ty)
                    covered |= 2;
                if (oy >= ty)
                    covered |= 8;
            }
        }
    }
    return ~covered & 15;
}

/**
 * @brief corners_from() for a single tile, finding its own start index.
 *
 * @param index The tile to examine.
 * @return Exposed-corner bits, as corners_from().
 */
static char exposed_corners(unsigned char index)
{
    return corners_from(index, game_neighbor_start(&game, index));
}

/**
 * @brief Clear the rounded-corner pixels in one face row.
 *
 * Same rounding as tile() applies inline; used by toggle_highlight() so the
 * XOR mask leaves the corner pixels alone.
 *
 * @param pixels The row's 3 bytes, modified in place.
 * @param row Tile row: only 1 (top) and GAME_FACE_HEIGHT - 2 (bottom) change.
 * @param corners Exposed-corner bits, as corners_from().
 */
static void trim_corners(unsigned char *pixels, char row, char corners)
{
    char ends = row == 1 ? corners & 3 :
                row == GAME_FACE_HEIGHT - 2 ? corners >> 2 : 0;
    if (ends & 1)
        pixels[0] &= 0xbf;
    if (ends & 2)
        pixels[2] &= 0xdf;
}

/**
 * @brief Draw one tile (face, right rim and bottom rim) onto the canvas.
 *
 * Rows outside clip_top..clip_bottom are skipped and columns outside
 * clip_left..clip_right are masked by blit_setup(). A normal face is drawn
 * inverted; a highlighted one shows the ink as is.
 *
 * @param x Pixel column of the tile's left edge.
 * @param y Pixel line of the tile's top edge.
 * @param type Face index into tile_faces.
 * @param highlight true for a selected, cursor or hint tile.
 * @param corners Exposed-corner bits to round, as corners_from().
 */
static void tile(unsigned x, char y, char type, bool highlight, char corners)
{
    const unsigned char *ink = tile_faces[(unsigned char)type][0];
    char *addr = canvas + pixel_offset(x, y);
    unsigned char flip0 = 0, flip1 = 0, flip2 = 0;
    /* Rows first..last-1 lie inside clip_top..clip_bottom; line is the
     * pixel line within the character cell, for stepping addr. */
    char row, line = y & 7;
    char first = clip_top > y ? clip_top - y : 0;
    char last = clip_bottom - y < GAME_DRAW_HEIGHT ? clip_bottom - y : GAME_DRAW_HEIGHT;
    if (!highlight) {
        flip0 = 0x7f;
        flip1 = 0xff;
        flip2 = 0xe0;
    }
    blit_setup(x, false);
    rom_out();
    for (row = 0; row < GAME_DRAW_HEIGHT; row++) {
        unsigned char p0 = 0, p1 = 0, p2 = 0;
        if (row == GAME_FACE_HEIGHT) {
            p0 = 0x3f;
            p1 = 0xff;
            p2 = 0xf8;
        } else if (row > 0 && row < GAME_FACE_HEIGHT - 1) {
            p0 = (ink[0] >> 1) ^ flip0;
            p1 = ((ink[0] << 7) | (ink[1] >> 1)) ^ flip1;
            p2 = ((ink[1] << 7) | (ink[2] >> 1)) ^ flip2;
            ink += 3;
            /* Rounded corners (as trim_corners) on the first and last face rows. */
            if (row == 1 || row == GAME_FACE_HEIGHT - 2) {
                char ends = row == 1 ? corners & 3 : corners >> 2;
                if (ends & 1)
                    p0 &= 0xbf;
                if (ends & 2)
                    p2 &= 0xdf;
            }
        }
        if (row > 1 && row < GAME_FACE_HEIGHT)
            p2 |= 0x08;
        if (row >= first && row < last)
            blit(addr, p0, p1, p2);
        if (line == 7) {
            addr += 313;
            line = 0;
        } else {
            addr++;
            line++;
        }
    }
    rom_in();
}

/**
 * @brief Draw a string onto the canvas in the system font.
 *
 * @param col Character column, 0-39.
 * @param row Character row, 0-24.
 * @param text NUL-terminated PETSCII string.
 */
static void bitmap_text(char col, char row, const char *text)
{
    unsigned offset = (unsigned)row * 320 + (unsigned)col * 8;
    while (*text) {
        char code = c64os_scrcode(*text++);
        c64os_font_glyph(canvas + offset, code);
        offset += 8;
    }
}

/**
 * @brief Draw a string on the bottom text row, raised one pixel.
 *
 * Raised so it clears the frame line at Y=199: glyph line 0 goes to the
 * last pixel line of row 23 (below every tile), lines 1-7 to lines 0-6 of
 * row 24. Line 7 of row 24 stays the frame.
 *
 * @param col Character column, 0-39.
 * @param text NUL-terminated PETSCII string.
 */
static void bitmap_text_bottom(char col, const char *text)
{
    unsigned offset = 24 * 320 + (unsigned)col * 8;
    char glyph[8], i;
    while (*text) {
        c64os_font_glyph(glyph, c64os_scrcode(*text++));
        canvas[offset - 320 + 7] = glyph[0];
        for (i = 1; i < 8; i++)
            canvas[offset + i - 1] = glyph[i];
        offset += 8;
    }
}

/**
 * @brief Draw the key help line at the bottom of the board.
 *
 * Also used by redraw_tile_area() to repair the line's top pixel row.
 */
static void draw_help_bottom(void)
{
    bitmap_text_bottom(3, p"R NEXT SPACE PICK U UNDO H HINT");
}

/**
 * @brief Draw every remaining tile that overlaps the clip rectangle.
 *
 * Tiles are drawn in index order (bottom layer first), so higher tiles
 * overdraw lower ones. Highlights come from selected, cursor and the hint
 * pair.
 */
static void draw_tiles(void)
{
    unsigned char i, start = 0;
    for (i = 0; i < GAME_TILES; i++) {
        const struct GameTile *t = &game.tiles[i];
        if (!t->removed && (unsigned)t->x + GAME_DRAW_WIDTH > (unsigned)clip_left * 8 &&
            t->x < (unsigned)clip_right * 8 &&
            t->y + GAME_DRAW_HEIGHT > clip_top && t->y < clip_bottom) {
            /* Tiles are sorted by layer and row, so the first possible
             * neighbour only moves forward: the same index as
             * game_neighbor_start(), without walking back from each tile. */
            while (game.tiles[start].z != t->z ||
                   game.tiles[start].y + GAME_PITCH_Y < t->y)
                start++;
            tile(t->x, t->y, t->type,
                 i == selected || i == cursor || i == hint_first || i == hint_second,
                 corners_from(i, start));
        }
    }
}

/**
 * @brief Draw a zero-padded decimal number onto the canvas.
 *
 * @param col Character column, 0-39.
 * @param row Character row, 0-24.
 * @param value The number; only its lowest digits are shown.
 * @param digits Number of digits to draw, 1-4.
 */
static void draw_number(char col, char row, unsigned value, char digits)
{
    char text[5];
    text[digits] = 0;
    while (digits--) {
        text[digits] = 0x30 + value % 10;
        value /= 10;
    }
    bitmap_text(col, row, text);
}

/**
 * @brief Redraw the tiles-left count, the score and the notice on the board.
 *
 * Does nothing while the board is not on screen (see can_draw()).
 */
static void draw_status(void)
{
    if (!can_draw())
        return;
    bitmap_text(2, 3, p"LEFT:");
    draw_number(8, 3, game.remaining, 3);
    draw_number(33, 1, score, 4);
    memset(canvas + 3 * 320 + 13 * 8, 0, 25 * 8);   /* the notice field */
    bitmap_text(13, 3, notice);
}

/**
 * @brief Draw the whole board from the game state.
 *
 * Clears the bitmap and draws the titles, help, status, all tiles and a
 * one-pixel frame; resets the clip rectangle to the full screen and sets
 * drawn. Does nothing (and clears drawn) while the bitmap does not own
 * $E000.
 */
static void render_bitmap(void)
{
    char x, y;
    if (!own_bitmap()) {
        drawn = false;
        return;
    }
    drawn = true;
    clip_left = clip_top = 0;
    clip_right = 40;
    clip_bottom = 200;
    memset(canvas, 0, BITMAP_SIZE);
    bitmap_text(9, 1, p"SHANGHAI - MAHJONG  PTS:");
    bitmap_text(1, 2, p"B TEXT S SPLIT N RESTART D NEW Q QUIT");
    draw_help_bottom();
    draw_status();
    draw_tiles();

    /* Single-pixel outer frame exposes clipping and bitmap addressing errors.
     * The sides step through each character row with a pointer: Oscar64
     * 1.32.273 hoisted the low byte of pixel_offset's result out of a
     * "bitmap[pixel_offset(0, y)]" loop, scattering the side lines. */
    {
        char *row = canvas;
        rom_out();
        for (y = 0; y < 25; y++) {
            for (x = 0; x < 8; x++) {
                row[x] |= 0x80;
                row[312 + x] |= 1;
            }
            row += 320;
        }
        rom_in();
    }
    for (x = 0; x < 40; x++) {
        canvas[(unsigned)x * 8] = 0xff;
        canvas[7680 + (unsigned)x * 8 + 7] = 0xff;
    }
}

/**
 * @brief Flip a tile's highlight in place by XORing its visible face.
 *
 * Only the face area not hidden by higher tiles is inverted, and rounded
 * corners are left alone, so no other tile needs redrawing. Does nothing
 * while the board is not on screen.
 *
 * @param chosen Tile index, or GAME_NONE for nothing.
 */
static void toggle_highlight(char chosen)
{
    const struct GameTile *t;
    unsigned long rows[GAME_FACE_HEIGHT - 2];
    unsigned tx;
    unsigned char index;
    char *addr;
    char ty, row, corners;
    if (chosen == GAME_NONE || !can_draw())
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

    addr = canvas + pixel_offset(tx, ty + 1);
    blit_setup(tx, true);
    rom_out();
    for (row = 0; row < GAME_FACE_HEIGHT - 2; row++) {
        unsigned char pixels[3];
        pixels[0] = rows[row] >> 16;
        pixels[1] = rows[row] >> 8;
        pixels[2] = rows[row];
        trim_corners(pixels, row + 1, corners);
        blit(addr, pixels[0], pixels[1], pixels[2]);
        addr += ((ty + row + 1) & 7) == 7 ? 313 : 1;
    }
    rom_in();
}

/**
 * @brief Move the cursor, selection and hint highlights to new tiles.
 *
 * Toggles only the remaining tiles whose highlighted state changes, then
 * stores the new indexes. Any of them may be GAME_NONE.
 *
 * @param next_cursor New keyboard cursor tile.
 * @param next_selected New selected (first picked) tile.
 * @param next_first First tile of the hint pair.
 * @param next_second Second tile of the hint pair.
 */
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

/**
 * @brief Move the cursor and selection highlights and clear any hint.
 *
 * @param next_cursor New keyboard cursor tile, or GAME_NONE.
 * @param next_selected New selected tile, or GAME_NONE.
 */
static void move_highlights(unsigned char next_cursor, unsigned char next_selected)
{
    set_highlights(next_cursor, next_selected, GAME_NONE, GAME_NONE);
}

/* Character rows a removal redraw spans: (y-2)&~7 to (y+29)&~7, at most 32
 * pixels. The area is composed here off screen, so the cleared (black) area
 * never shows; then it is copied to the screen in one go. */
#define STRIP_ROWS 4
static char strip[STRIP_ROWS * 320];

/**
 * @brief Redraw the board around a tile that was removed or restored.
 *
 * Clips to the tile's character cells plus its neighbours' rims and
 * rounded corners, composes them in the off-screen strip, copies the result
 * to the screen and restores the full-screen clip rectangle. Does nothing
 * while the board is not on screen.
 *
 * @param index The tile whose area to redraw (it may be removed).
 */
static void redraw_tile_area(unsigned char index)
{
    const struct GameTile *t = &game.tiles[index];
    char y;
    unsigned left, width;
    char *screen = SHANGHAI_BITMAP;
    if (!can_draw())
        return;
    /* Include adjacent rims and rounded corners, even at unaligned origins. */
    clip_left = t->x > 1 ? (t->x - 2) >> 3 : 0;
    clip_right = (t->x + GAME_DRAW_WIDTH + 9) >> 3;
    if (clip_right > 40)
        clip_right = 40;
    clip_top = t->y > 1 ? (t->y - 2) & 0xf8 : 0;
    clip_bottom = (t->y + GAME_DRAW_HEIGHT + 9) & 0xf8;
    left = (unsigned)clip_left * 8;
    width = (unsigned)(clip_right - clip_left) * 8;
    /* The strip stands in for the screen rows clip_top..clip_bottom: the same
     * offsets, shifted up by its first row. A taller area (none is) would be
     * drawn on screen directly. */
    if (clip_bottom - clip_top <= STRIP_ROWS * 8)
        canvas = strip - (unsigned)(clip_top >> 3) * 320;
    /* Each character row is contiguous in the C64 bitmap's cell layout.
     * The start is computed per row with pixel_offset: Oscar64 miscompiled
     * the previous "(clip_top >> 3) * 320 + clip_left * 8" form (the low
     * byte came from a stale register), starting each cleared strip 4 bytes
     * late and wiping the top lines of the next column. */
    for (y = clip_top; y < clip_bottom; y += 8)
        memset(canvas + pixel_offset(left, y), 0, width);
    draw_tiles();
    if (canvas != screen) {
        for (y = clip_top; y < clip_bottom; y += 8)
            memcpy(screen + pixel_offset(left, y), canvas + pixel_offset(left, y), width);
        canvas = screen;
    }
    /* Clearing character row 23 also erased the raised help text's top line. */
    if (clip_bottom > 23 * 8)
        draw_help_bottom();
    clip_left = clip_top = 0;
    clip_right = 40;
    clip_bottom = 200;
}

/**
 * @brief Wait about a quarter second (15 jiffies).
 *
 * Busy-waits on the jiffy clock (the IRQ keeps running during callbacks).
 * Hosted and emulated tests have no clock: they skip it (SHANGHAI_NO_PAUSE).
 */
static void pause_briefly(void)
{
#if defined(__C64__) && !defined(SHANGHAI_NO_PAUSE)
    volatile unsigned char *jiffy = (volatile unsigned char *)C64OS_SDK_SERVICE_JIFFYLO;
    unsigned char start = *jiffy;
    while ((unsigned char)(*jiffy - start) < 15)
        ;
#endif
}

/**
 * @brief Pick a tile with the mouse or keyboard and act on it.
 *
 * Selects a free tile, deselects it when picked again, or, as the second
 * pick, removes a matching pair (scoring it and redrawing both areas) or
 * keeps only the first pick selected. Sets the notice and updates the
 * status line.
 *
 * @param index The tile picked, or GAME_NONE (a click off the tiles) to
 *              clear the highlights.
 */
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
    } else {
        /* Show the second pick selected for a moment first, then remove the
         * pair or deselect it. */
        move_highlights(index, first);
        upload_bitmap();
        pause_briefly();
        if (!game_match(game.tiles[first].type, game.tiles[index].type)) {
            /* Keep only the first pick highlighted; the keyboard cursor
             * returns to it, so the mismatched tile is not left selected. */
            move_highlights(first, first);
            notice = p"NO MATCH";
        } else if (game_remove(&game, first, index)) {
            move_highlights(GAME_NONE, GAME_NONE);
            score_pair();
            notice = game.remaining == 0 ? p"YOU WIN! D NEW N RESTART" :
                     game_has_pair(&game) ? p"PAIR REMOVED" : no_pairs;
            redraw_tile_area(first);
            redraw_tile_area(index);
        }
    }
    draw_status();
    upload_bitmap();
}

/**
 * @brief Put the last removed pair back on the board (U key).
 *
 * Clears the highlights, costs 80 points when there is a pair to restore,
 * redraws both tiles' areas and the status, and marks the layer for redraw.
 */
static void undo_pair(void)
{
    unsigned char first, second;
    move_highlights(GAME_NONE, GAME_NONE);
    if (game_undo(&game, &first, &second)) {
        /* At least the pair's points (30 at most) and 50 more. */
        lose_points(80);
        notice = p"PAIR RESTORED";
        redraw_tile_area(first);
        redraw_tile_area(second);
    } else
        notice = p"NOTHING TO UNDO";
    draw_status();
    upload_bitmap();
    os_markredraw(layer.index);
}

/**
 * @brief Highlight a matching pair as a hint (H key).
 *
 * Prefers the next pair of the deal's solution; off the solution it shows
 * any free pair and warns that it may lead nowhere. Showing a pair costs
 * 100 points, or half the score if that is less than 200.
 */
static void show_hint(void)
{
    unsigned char first, second;
    if (!game_hint(&game, &first, &second))
        /* Off the solution: still show a pair, but it may lead nowhere. */
        notice = game_find_pair(&game, &first, &second) ? p"OFF THE SOLUTION - U UNDO" :
                                                          no_pairs;
    else if (first != GAME_NONE)
        notice = p"HINT: MATCH THESE TILES";
    if (first != GAME_NONE)   /* 100 points, or half the score if less */
        lose_points(score < 200 ? score >> 1 : 100);
    set_highlights(GAME_NONE, GAME_NONE, first, second);
    draw_status();
    upload_bitmap();
    os_markredraw(layer.index);
}

/** @brief Claim $E000 for the bitmap, then draw the board there. */
static void install_bitmap(void)
{
    os_gfx_set(&gfx);
    render_bitmap();
}

/**
 * @brief Toggle between the full-screen board and the text screen (B key).
 *
 * Installs the bitmap first if it is not in high memory, and resets the
 * split row to 24 (no split).
 */
static void fullscreen(void)
{
    if (!(C64OS_HIMEM_USE & C64OS_HIMEM_BITMAP))
        install_bitmap();
    C64OS_GFX_SPLIT = 24;
    os_gfx_flags(C64OS_REDRAW_FLAGS ^ C64OS_GFX_FULLSCREEN);
    os_markredraw(layer.index);
}

/**
 * @brief Toggle the split screen (S key).
 *
 * Leaves full-screen mode and switches the split row between 5 (board
 * below the text) and 24 (no split). Installs the bitmap first if it is
 * not in high memory.
 */
static void split_screen(void)
{
    if (!(C64OS_HIMEM_USE & C64OS_HIMEM_BITMAP))
        install_bitmap();
    os_gfx_flags(C64OS_REDRAW_FLAGS & ~C64OS_GFX_FULLSCREEN);
    C64OS_GFX_SPLIT = C64OS_GFX_SPLIT == 5 ? 24 : 5;
    os_markredraw(layer.index);
}

/**
 * @brief Application initializer, called once by the runtime at launch.
 *
 * Seeds the deal from the jiffy clock (on the C64), deals a Turtle game,
 * pushes the screen layer and loads gfx.lib; alerts if that fails. The
 * bitmap itself is installed by the first c64os_draw().
 */
void c64os_init(void)
{
#ifdef __C64__
    deal_seed = ((unsigned)*(volatile unsigned char *)C64OS_SDK_SERVICE_JIFFYMI << 8) |
                *(volatile unsigned char *)C64OS_SDK_SERVICE_JIFFYLO;
#endif
    layout = GAME_TURTLE;
    game_new(&game, deal_seed, layout);
    reset_score();
    notice = ready;
    os_layerpush(&layer);
    available = os_gfx_load();
    if (!available)
        os_alert();
}

/** @brief Teardown before quitting: unload gfx.lib. */
void c64os_willquit(void)
{
    os_gfx_unload();
}

/**
 * @brief Timer notification; intentionally empty.
 *
 * No timers are queued: the victory dragon and its animation were removed
 * to leave enough free pages for Utilities such as About This App.
 */
void c64os_tick(void)
{
}

/**
 * @brief Layer draw notification: draw the text screen.
 *
 * On the first call sets the colours and installs the bitmap; later it
 * reinstalls graphics a Utility displaced, or catches up a lost board.
 * Then draws the title, key help, layout name and notice on the text
 * screen, or an error if gfx.lib could not be loaded.
 */
void c64os_draw(void)
{
    static const char *const help[] = {
        p"B board  S split  Q quit",
        p"R next tile  SPACE pick",
        p"N restart  D new deal",
        p"U undo  H hint (cost points)",
        p"Match two free tiles: uncovered,",
        p"left or right side open."
    };
    unsigned char i;
    if (available && !prepared) {
        memset(colors, (C_WHITE << 4) | C_BLACK, sizeof(colors));
        prepared = true;
        install_bitmap();
    } else if (available && C64OS_HIMEM_USE == 0 &&
               ((C64OS_REDRAW_FLAGS & C64OS_GFX_FULLSCREEN) ||
                C64OS_GFX_SPLIT != 24)) {
        /* Restore graphics a Utility displaced, but only while they are on
         * screen: himemuse is also 0 while a Utility is still being loaded
         * into $E000, and reinstalling then would overwrite its code. In
         * text mode B/S reinstall the bitmap on demand. */
        install_bitmap();
    } else if (available && prepared)
        upload_bitmap();   /* catch up if the board was lost */

    c64os_clear_text(C_LGREY, ' ');
    c64os_put_text(2, 3, C_WHITE, p"SHANGHAI - MAHJONG");
    if (!available) {
        c64os_put_text(6, 3, C_LRED, p"Could not load gfx.lib.");
        return;
    }
    /* One table keeps this screen small: the image has little room left. */
    for (i = 0; i < sizeof(help) / sizeof(help[0]); i++)
        c64os_put_text(6 + i + (i > 3), 3, C_LGREY, help[i]);
    c64os_put_text(16, 3, C_LGREY, layout == GAME_TURTLE ? p"Layout: Turtle" :
                                                           p"Layout: Pyramid");
    c64os_put_text(18, 3, C_WHITE, notice);
}

/**
 * @brief Handle a printable key; menu actions also arrive here.
 *
 * Q quits at any time. The other keys work once the bitmap is set up:
 * B/S screen modes, R/SPACE/P/RETURN cursor and pick, U undo, H hint, and
 * N/D/T/Y restart or deal (T/Y also pick the layout), which reset the
 * highlights and score and redraw the board.
 *
 * @param petscii The key's PETSCII code, or a menu action code.
 * @return true if handled; false lets the event propagate.
 */
bool c64os_key(char petscii)
{
    if (petscii == 0x51) {
        os_quitapp();
        return true;
    }
    if (!available || !prepared)
        return false;
    switch (petscii) {
    case ACTION_NEW:
    case ACTION_TURTLE:
    case ACTION_PYRAMID:
        /* Dealing takes most of a second: say so on the board first. */
        notice = p"SHUFFLING...";
        draw_status();
        upload_bitmap();
        break;
    }
    switch (petscii) {
    case ACTION_BITMAP:
        fullscreen();
        return true;
    case ACTION_SPLIT:
        split_screen();
        return true;
    case ACTION_NEXT:
        move_highlights(game_next(&game, cursor), selected);
        upload_bitmap();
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
    reset_score();
    notice = ready;
    render_bitmap();
    upload_bitmap();
    os_markredraw(layer.index);
    return true;
}

/**
 * @brief Handle a mouse event: a left click picks the tile under it.
 *
 * Ignored while a Utility uses high memory, outside the visible part of
 * the board (text-only screen or the text above a split) and for anything
 * but a left click.
 *
 * @param x Pointer column in bitmap pixels, 0-319.
 * @param y Pointer line in bitmap pixels, 0-199.
 * @param flags Event type in the low nibble, plus modifiers.
 * @return true if the click was handled; false lets it propagate.
 */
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

/**
 * @brief Message handler for menu enquiries and menu commands.
 *
 * MC_MENQ reports each menu item's state: disabled before the bitmap is
 * set up (except Quit) and Undo with no history; selected for the active
 * screen mode and layout. MC_MNU runs the action through c64os_key(),
 * except Quit. Other messages are left unhandled.
 *
 * @param cmd Message command (MC_MENQ, MC_MNU, ...).
 * @param x The menu item's action code (ACTION_*).
 * @param handled Set to true when the message was handled.
 * @return MNU_DIS, MNU_SEL or MNU_ENABLED for MC_MENQ; otherwise 0.
 */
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
