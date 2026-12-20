#include <stdbool.h>
#include <stdio.h>
#include <assert.h>
#ifdef OSCAR_NATIVE_ALL
#include <stdlib.h>
#pragma region(main, 0x0880, 0xd000, , , {code, data, bss, heap, stack})
#pragma heapsize(0)
#pragma stacksize(512)
#undef assert
#define assert(condition) ((condition) ? (void)0 : test_fail(__LINE__))
/**
 * @brief Report a failed assertion and exit (Oscar64 build only).
 *
 * Replaces the standard assert() in the emulator build, where the C
 * library assert is not usable.
 *
 * @param line Source line number of the failed assertion.
 */
static void test_fail(unsigned line)
{
    printf("Assertion failed at line %u\n", line);
    exit(-1);
}
#endif
#define SHANGHAI_NO_PAUSE
#define SHANGHAI_NO_CLOCK
#include "../ccommon/c64os/oscar64/c64os.h"
/* main.c draws straight into $E000 on the C64; here into a plain array. */
static char test_bitmap[8000];
#define SHANGHAI_BITMAP test_bitmap
static char test_himem_use = C64OS_HIMEM_BITMAP;
#undef C64OS_HIMEM_USE
#define C64OS_HIMEM_USE test_himem_use
/* Ignore Oscar64's PETSCII literal prefix in this host-side test. */
#define p
#include "../main.c"
#include "../game.c"
#undef p

static unsigned uploads;
static unsigned timer_queues, alerts;
static bool timer_full;
/** @brief Stub: ignores layer @p p (the test has no C64 OS). */
void os_layerpush(struct C64OSLayer *p) {}
/** @brief Stub: ignores redraw flags @p i (the test has no C64 OS). */
void os_markredraw(char i) {}
/** @brief Stub: quitting does nothing (the test has no C64 OS). */
void os_quitapp(void) {}
/** @brief Stub: pretends the graphics driver loaded; @return true. */
bool os_gfx_load(void) { return true; }
/** @brief Stub: unloading graphics does nothing (no C64 OS). */
void os_gfx_unload(void) {}
/** @brief Stub: ignores graphics context @p p (no C64 OS). */
void os_gfx_set(const struct C64OSGfxCtx *p) {}
/** @brief Stub: ignores graphics flags @p f (no C64 OS). */
void os_gfx_flags(char f) {}
/** @brief Stub: counts bitmap uploads in uploads; @p p is ignored. */
void os_gfx_bitmap(const char *p) { uploads++; }
/** @brief Stub: counts alert beeps in alerts (no C64 OS). */
void os_alert(void) { alerts++; }
/**
 * @brief Stub: count a timer queue request and simulate its outcome.
 *
 * @param timer Timer to queue; its cancel flag is cleared on success.
 * @return false when timer_full simulates a full queue, otherwise true.
 */
bool os_timequeue(struct C64OSTimer *timer)
{
    timer_queues++;
    if (timer_full)
        return false;
    timer->status &= ~C64OS_SDK_TIMERS_TCANCEL;
    return true;
}
/** @brief Stub: ignores clearing text to char @p c, colour @p f. */
void c64os_clear_text(char c, char f) {}
/** @brief Stub: ignores text @p s at row @p r, column @p c, @p color. */
void c64os_put_text(char r, char c, char color, const char *s) {}
/** @brief Stub: map @p c to a screen code; @return the low 6 bits. */
char c64os_scrcode(char c) { return c & 63; }
/**
 * @brief Deterministic stand-in for the OS font glyph read from RAM under
 *        I/O.
 *
 * @param dst Receives the 8 glyph bytes.
 * @param code Screen code of the character; each code gets its own pattern.
 */
void c64os_font_glyph(char *dst, char code)
{
    for (unsigned i = 0; i < 8; i++)
        dst[i] = (char)(((unsigned char)code * 8 + i) * 31);
}
/** @brief Stub: draw callback thunk, unused in the test. */
void c64os_draw_thunk(void) {}
/** @brief Stub: printable-key callback thunk, unused in the test. */
void c64os_kprnt_thunk(void) {}
/** @brief Stub: mouse callback thunk, unused in the test. */
void c64os_mouse_thunk(void) {}
/** @brief Stub: timer callback thunk, unused in the test. */
void c64os_timer_thunk(void) {}

/**
 * @brief Start a Pyramid game with a fixed, known tile arrangement.
 *
 * Every row of every layer holds mirrored pairs (outermost tiles match),
 * so peeling rows from both ends, highest layer first, solves the board.
 * The last four pairs use bonus faces that match within their group.
 */
static void fixed_deal(void)
{
    static const unsigned char widths[] = {12, 8, 4, 2};
    static const unsigned char heights[] = {8, 4, 3, 2};
    static const unsigned char types[] = {
        0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
        9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17,
        18, 18, 19, 19, 20, 20, 21, 21, 22, 22, 23, 23, 24, 24, 25, 25, 26, 26,
        27, 27, 28, 28, 29, 29, 30, 30, 31, 31, 32, 32, 33, 33, 34, 36, 38, 40
    };
    unsigned char index = 0, pair = 0;
    layout = GAME_PYRAMID;
    game_new(&game, 1, layout);
    for (unsigned z = 0; z < 4; z++)
        for (unsigned y = 0; y < heights[z]; y++) {
            for (unsigned x = 0; x < widths[z] / 2; x++) {
                unsigned char type = types[pair];
                game.tiles[index + x].type = type;
                game.tiles[index + widths[z] - 1 - x].type = type + (pair >= 68);
                pair++;
            }
            index += widths[z];
        }
}

/**
 * @brief Check that the incrementally updated bitmap matches a full redraw.
 *
 * Saves the current bitmap, re-renders the whole screen with
 * render_bitmap() and asserts both are identical, printing the first
 * differing byte offset if not.
 */
static void check_reference(void)
{
    static unsigned char actual[8000];
    memcpy(actual, bitmap, sizeof(actual));
    render_bitmap();
    for (unsigned offset = 0; offset < sizeof(actual); offset++)
        if (actual[offset] != (unsigned char)bitmap[offset]) {
            printf("Bitmap mismatch at %u: actual %u, expected %u\n",
                   offset, (unsigned)actual[offset], (unsigned char)bitmap[offset]);
            break;
        }
    assert(!memcmp(actual, bitmap, sizeof(actual)));
}

/**
 * @brief Check removing matching pairs at the board corners.
 *
 * Removes two pairs of corner tiles via choose_tile() and verifies the
 * remaining count drops by two each time and that the partial redraws
 * match a full redraw.
 */
static void check_corner_removals(void)
{
    fixed_deal();
    game.tiles[11].type = game.tiles[95].type = GAME_DOTS;
    game.tiles[10].type = game.tiles[94].type = GAME_DOTS + 1;
    cursor = selected = GAME_NONE;
    notice = "CHOOSE MATCHING TILE";
    render_bitmap();
    choose_tile(11);
    choose_tile(95);
    assert(game.remaining == 142);
    check_reference();
    choose_tile(10);
    choose_tile(94);
    assert(game.remaining == 140);
    check_reference();
}

/**
 * @brief Check that choosing the selected tile again deselects it.
 *
 * Verifies selection and cursor are cleared and the screen is redrawn
 * correctly.
 */
static void check_deselection(void)
{
    fixed_deal();
    cursor = selected = GAME_NONE;
    notice = "CHOOSE MATCHING TILE";
    render_bitmap();
    choose_tile(0);
    assert(selected == 0);
    choose_tile(0);
    assert(selected == GAME_NONE && cursor == GAME_NONE);
    check_reference();
}

/**
 * @brief Read one pixel of the hires bitmap.
 *
 * @param x Screen x coordinate (0-319).
 * @param y Screen y coordinate (0-199).
 * @return true if the pixel is set.
 */
static bool bitmap_pixel(unsigned x, unsigned char y)
{
    return ((unsigned char)bitmap[pixel_offset(x, y)] & (0x80 >> (x & 7))) != 0;
}

/**
 * @brief Set up a board with only one matching pair (tiles 0 and 11) left.
 *
 * Clears selection, cursor and hints and draws the board.
 */
static void victory_deal(void)
{
    fixed_deal();
    for (unsigned i = 0; i < GAME_TILES; i++)
        game.tiles[i].removed = i != 0 && i != 11;
    game.tiles[0].type = game.tiles[11].type = GAME_DOTS;
    game.remaining = 2;
    cursor = selected = hint_first = hint_second = GAME_NONE;
    notice = "CHOOSE MATCHING TILE";
    render_bitmap();
}

/**
 * @brief Check clearing the last pair, the win notice, undo and restart.
 *
 * Verifies the win notice, that no victory picture is drawn over the empty
 * board, that undo brings the last pair back and that restart returns to
 * a full board with empty history, all with correct redraws.
 */
static void check_victory(void)
{
    victory_deal();
    choose_tile(0);
    choose_tile(11);
    assert(!game.remaining);
#ifdef OSCAR_NATIVE_ALL
    assert(!strcmp(notice, p"YOU WIN! D NEW N RESTART"));
#else
    assert(!strcmp(notice, "YOU WIN! D NEW N RESTART"));
#endif
    /* No victory picture: the cleared board stays empty. */
    for (unsigned y = 64; y < 144; y++)
        for (unsigned x = 72; x < 224; x++)
            assert(!bitmap_pixel(x, y));
    check_reference();
    undo_pair();
    assert(game.remaining == 2);
    check_reference();
    assert(c64os_key(ACTION_RESTART));
    assert(game.remaining == 144 && !game.history_count);
    check_reference();
}

/**
 * @brief Check tile edge and shadow drawing at every pixel alignment.
 *
 * For each of the 8 bit shifts, places a tile with right and lower
 * neighbours and verifies the shared edge pixels, hit testing, removal of
 * a pair and its undo, the corner where four tiles meet, highlights and a
 * tile on a higher layer overlapping the left edge.
 */
static void check_tile_edges(void)
{
    for (unsigned shift = 0; shift < 8; shift++) {
        unsigned x = 40 + shift;
        fixed_deal();
        for (unsigned i = 0; i < GAME_TILES; i++)
            game.tiles[i].removed = true;
        game.tiles[0] = (struct GameTile){x, 40, 0, GAME_DOTS, false};
        game.tiles[1] = (struct GameTile){x + GAME_PITCH_X, 40, 0, GAME_DOTS, true};
        game.tiles[12] = (struct GameTile){x, 40 + GAME_PITCH_Y, 0, GAME_DOTS, true};
        cursor = selected = hint_first = hint_second = GAME_NONE;
        notice = "CHOOSE MATCHING TILE";
        render_bitmap();
        assert(!bitmap_pixel(x + 20, 41));
        assert(bitmap_pixel(x + 20, 43));
        assert(!bitmap_pixel(x + 21, 41));
        assert(!bitmap_pixel(x + 1, 58));
        assert(bitmap_pixel(x + 3, 58));
        assert(!bitmap_pixel(x + 1, 59));
        assert(game_hit(&game, x + 20, 41) == 0);
        assert(!bitmap_pixel(x + 22, 41));
        assert(game_hit(&game, x + 22, 41) == GAME_NONE);

        game.tiles[1].removed = false;
        render_bitmap();
        assert(bitmap_pixel(x + 18, 41));
        assert(!bitmap_pixel(x + 19, 41));
        assert(bitmap_pixel(x + 20, 41));
        assert(bitmap_pixel(x + 21, 41));
        assert(bitmap_pixel(x + 20, 42));
        assert(game_hit(&game, x + 19, 41) == 1);
        assert(!bitmap_pixel(x + 1, 58));
        game.tiles[12].removed = false;
        game.remaining = 3;
        render_bitmap();
        assert(bitmap_pixel(x + 1, 56));
        assert(!bitmap_pixel(x + 1, 57));
        assert(bitmap_pixel(x + 1, 58));
        assert(bitmap_pixel(x + 1, 59));
        assert(bitmap_pixel(x + 2, 58));
        assert(game_hit(&game, x + 1, 57) == 12);
        choose_tile(1);
        choose_tile(12);
        assert(game.remaining == 1 && game.history_count == 1);
        assert(!bitmap_pixel(x + 20, 41));
        assert(!bitmap_pixel(x + 1, 58));
        assert(bitmap_pixel(x + 20, 43));
        assert(bitmap_pixel(x + 3, 58));
        assert(!bitmap_pixel(x + 21, 41));
        assert(bitmap_pixel(x + 20, 42));
        assert(!bitmap_pixel(x + 1, 59));
        assert(bitmap_pixel(x + 2, 58));
        for (unsigned y = 1; y <= 18; y++) {
            assert(bitmap_pixel(x + 20, 40 + y) == (y > 1));
            assert(!bitmap_pixel(x + 21, 40 + y));
            assert(!bitmap_pixel(x + 19, 40 + y) || y == 18);
        }
        for (unsigned col = 1; col <= 20; col++) {
            assert(bitmap_pixel(x + col, 58) == (col > 1));
            assert(!bitmap_pixel(x + col, 59));
            assert(!bitmap_pixel(x + col, 57) || col == 20);
        }
        check_reference();
        assert(c64os_key(ACTION_UNDO));
        assert(game.remaining == 3 && !game.history_count);
        assert(bitmap_pixel(x + 21, 41));
        assert(bitmap_pixel(x + 20, 42));
        assert(bitmap_pixel(x + 1, 59));
        assert(bitmap_pixel(x + 2, 58));
        check_reference();

        game.tiles[13] = (struct GameTile){x + GAME_PITCH_X, 40 + GAME_PITCH_Y, 0,
                                         GAME_DOTS, false};
        render_bitmap();
        for (unsigned y = 16; y <= 18; y++)
            for (unsigned col = 18; col <= 20; col++)
                assert(bitmap_pixel(x + col, 40 + y) == (col != 19 && y != 17));
        move_highlights(0, 0);
        check_reference();
        move_highlights(GAME_NONE, GAME_NONE);
        check_reference();
        game.tiles[13].removed = true;
        game.tiles[1].removed = game.tiles[12].removed = true;
        game.tiles[143] = (struct GameTile){x - GAME_FACE_WIDTH, 40, 1, GAME_DOTS, false};
        render_bitmap();
        assert(game_hit(&game, x, 41) == 143);
        move_highlights(0, 0);
        check_reference();
        move_highlights(GAME_NONE, GAME_NONE);
        check_reference();
    }
}

/**
 * @brief Check tile corners for every combination of neighbouring tiles.
 *
 * For each bit shift and each of the 16 combinations of tiles above,
 * left, right and below a centre tile, verifies which corner pixels are
 * set and that highlighting the centre tile redraws correctly.
 */
static void check_exposed_corners(void)
{
    for (unsigned shift = 0; shift < 8; shift++)
        for (unsigned neighbors = 0; neighbors < 16; neighbors++) {
            unsigned x = 64 + shift;
            for (unsigned i = 0; i < GAME_TILES; i++)
                game.tiles[i].removed = true;
            game.tiles[0] = (struct GameTile){x, 47, 0, GAME_DOTS, !(neighbors & 4)};
            game.tiles[1] = (struct GameTile){x - 19, 64, 0, GAME_DOTS, !(neighbors & 1)};
            game.tiles[2] = (struct GameTile){x, 64, 0, GAME_DOTS, false};
            game.tiles[3] = (struct GameTile){x + 19, 64, 0, GAME_DOTS, !(neighbors & 2)};
            game.tiles[4] = (struct GameTile){x, 81, 0, GAME_DOTS, !(neighbors & 8)};
            cursor = selected = hint_first = hint_second = GAME_NONE;
            render_bitmap();
            assert(bitmap_pixel(x + 1, 65) == ((neighbors & 5) != 0));
            assert(bitmap_pixel(x + 18, 65) == ((neighbors & 6) != 0));
            assert(bitmap_pixel(x + 1, 80) == ((neighbors & 9) != 0));
            assert(bitmap_pixel(x + 18, 80) == ((neighbors & 10) != 0));
            move_highlights(2, 2);
            check_reference();
            move_highlights(GAME_NONE, GAME_NONE);
            check_reference();
        }
}

/**
 * @brief Check the game rules: free tiles, removal, hit testing and pairs.
 *
 * Verifies a tile is free only with an open left or right side and nothing
 * on top (including partial overlaps by a higher tile), that only free
 * matching distinct tiles can be removed, that game_hit() finds the top
 * tile, and that game_next()/game_has_pair() report no moves when none
 * are left.
 */
static void check_rules(void)
{
    unsigned char i;
    fixed_deal();
    for (i = 0; i < GAME_TILES; i++)
        game.tiles[i].removed = true;
    game.tiles[0] = (struct GameTile){32, 38, 0, 0, false};
    game.tiles[1] = (struct GameTile){32 + GAME_PITCH_X, 38, 0, 0, false};
    game.tiles[2] = (struct GameTile){32 + 2 * GAME_PITCH_X, 38, 0, 1, false};
    assert(game_free(&game, 0));
    assert(!game_free(&game, 1));
    assert(game_free(&game, 2));
    assert(!game_remove(&game, 0, 0));
    assert(!game_remove(&game, 0, 1));
    assert(!game_remove(&game, 0, 2));
    assert(!game_free(&game, GAME_NONE));
    assert(!game.history_count);
    game.tiles[143] = (struct GameTile){40, 46, 3, 0, false};
    assert(!game_free(&game, 0));
    assert(game_hit(&game, 45, 50) == 143);
    assert(game_hit(&game, 319, 199) == GAME_NONE);
    game.tiles[143].removed = true;
    assert(game_free(&game, 0));
    game.tiles[143] = (struct GameTile){51, 55, 3, 0, false};
    assert(!game_free(&game, 0));
    game.tiles[143].x = 52;
    assert(game_free(&game, 0));
    game.tiles[143].x = 51;
    game.tiles[143].y = 56;
    assert(game_free(&game, 0));
    game.tiles[143].removed = true;
    game.tiles[2].removed = true;
    assert(game_free(&game, 1));
    assert(game_remove(&game, 0, 1));
    assert(!game_remove(&game, 0, 1));
    assert(game_next(&game, GAME_NONE) == GAME_NONE);
    assert(!game_has_pair(&game));
}

/**
 * @brief Check undo, hints and restart, including their menu states.
 *
 * Verifies undo is disabled with no history, hints show a free matching
 * pair without changing the selection, taking hinted pairs records
 * history, undo restores pairs in reverse order and clears hints, restart
 * empties history, and a hint with no available pair shows nothing.
 */
static void check_undo_and_hints(void)
{
    unsigned char first, second;
    struct GamePair pairs[2];
    bool handled = false;
    fixed_deal();
    assert(c64os_key(ACTION_RESTART));
    assert(c64os_msgcmd(MC_MENQ, ACTION_UNDO, &handled) == MNU_DIS && handled);
    assert(!game_undo(&game, &first, &second));
    assert(c64os_key(ACTION_UNDO));
    assert(game.remaining == 144 && !game.history_count);
    check_reference();
    for (unsigned i = 0; i < 2; i++) {
        assert(c64os_key(ACTION_HINT));
        first = hint_first;
        second = hint_second;
        assert(first != second && first != GAME_NONE && second != GAME_NONE);
        assert(game_free(&game, first) && game_free(&game, second));
        assert(game_match(game.tiles[first].type, game.tiles[second].type));
        assert(selected == GAME_NONE && cursor == GAME_NONE);
        assert(game.history_count == i);
        check_reference();
        pairs[i].first = first;
        pairs[i].second = second;
        choose_tile(first);
        assert(hint_first == GAME_NONE && hint_second == GAME_NONE);
        choose_tile(second);
        assert(game.history_count == i + 1);
        check_reference();
    }
    assert(c64os_msgcmd(MC_MENQ, ACTION_UNDO, &handled) == MNU_ENABLED);
    assert(c64os_key(ACTION_HINT));
    check_reference();
    for (unsigned i = 2; i; i--) {
        assert(c64os_key(ACTION_UNDO));
        assert(!game.tiles[pairs[i - 1].first].removed);
        assert(!game.tiles[pairs[i - 1].second].removed);
        assert(game.remaining == 144 - (i - 1) * 2);
        assert(game.history_count == i - 1);
        assert(hint_first == GAME_NONE && hint_second == GAME_NONE);
        check_reference();
    }
    assert(c64os_key(ACTION_HINT));
    first = hint_first;
    second = hint_second;
    choose_tile(first);
    choose_tile(second);
    assert(c64os_key(ACTION_RESTART));
    assert(!game.history_count && !game_undo(&game, &first, &second));
    assert(hint_first == GAME_NONE && hint_second == GAME_NONE);
    check_reference();

    for (unsigned i = 0; i < GAME_TILES; i++)
        game.tiles[i].removed = true;
    game.tiles[0].removed = game.tiles[11].removed = false;
    game.tiles[0].type = GAME_DOTS;
    game.tiles[11].type = GAME_BAMBOO;
    game.remaining = 2;
    render_bitmap();
    assert(!game_find_pair(&game, &first, &second));
    assert(first == GAME_NONE && second == GAME_NONE);
    assert(c64os_key(ACTION_HINT));
    assert(hint_first == GAME_NONE && hint_second == GAME_NONE);
    assert(game.remaining == 2 && !game.history_count);
    check_reference();
}

/**
 * @brief Replay the deal order to prove the deal is solvable.
 *
 * Independently find a solution using the public rules, not the deal PRNG.
 * game_new leaves the order it dealt in game.history; replaying it proves
 * the deal is solvable under the real rules (game_remove checks freeness).
 */
static void replay_deal(void)
{
    static struct GamePair order[GAME_TILES / 2];
    memcpy(order, game.history, sizeof(order));
    for (unsigned i = 0; i < GAME_TILES / 2; i++)
        assert(game_remove(&game, order[i].first, order[i].second));
}

/**
 * @brief Check that random deals vary and spread pairs over the layout.
 *
 * Different seeds must move pairs around, not only relabel them, and pairs
 * must span rows and layers rather than staying inside one row.
 *
 * @param shape Layout to deal (GAME_PYRAMID or GAME_TURTLE).
 */
static void check_deal_shapes(unsigned char shape)
{
    static unsigned char partner[GAME_TILES], previous[GAME_TILES];
    unsigned same_partner = 0, cross_layer = 0, cross_row = 0;
    for (unsigned seed = 1; seed <= 20; seed++) {
        game_new(&game, seed, shape);
        for (unsigned i = 0; i < GAME_TILES / 2; i++) {
            unsigned char a = game.history[i].first, b = game.history[i].second;
            partner[a] = b;
            partner[b] = a;
            cross_layer += game.tiles[a].z != game.tiles[b].z;
            cross_row += game.tiles[a].y != game.tiles[b].y;
        }
        if (seed > 1)
            for (unsigned i = 0; i < GAME_TILES; i++)
                same_partner += partner[i] == previous[i];
        memcpy(previous, partner, sizeof(previous));
    }
    /* 19 seed pairs x 144 tiles: identical pairings would give 2736. */
    assert(same_partner < 300);
    assert(cross_layer > 200 && cross_row > 400);
}

/**
 * @brief Check seeded Pyramid deals and the New and Restart actions.
 *
 * For several seeds, verifies the face counts (4 of each suit tile, 1 of
 * each bonus tile), on-screen placement, that the deal is reproducible
 * and solvable, and that undo and restart return to the initial deal.
 * Then checks that Restart keeps the deal and New deals a different one,
 * both clearing history, selection and hints.
 */
static void check_random_deals(void)
{
    static struct GameTile initial[GAME_TILES];
    static unsigned char previous[GAME_TILES];
    static const unsigned short seeds[] = {0, 1, 2, 255, 256, 32768, 65535};
    unsigned char first, second;
    for (unsigned s = 0; s < sizeof(seeds) / sizeof(seeds[0]); s++) {
        unsigned char counts[GAME_FACES] = {0};
        bool changed = false;
        game_new(&game, seeds[s], GAME_PYRAMID);
        assert(game.remaining == GAME_TILES && !game.history_count);
        memcpy(initial, game.tiles, sizeof(initial));
        for (unsigned i = 0; i < GAME_TILES; i++) {
            if (game.tiles[i].type >= GAME_FACES || game.tiles[i].removed)
                printf("Seed %u tile %u: face %u removed %u\n", (unsigned)seeds[s], i,
                       (unsigned)game.tiles[i].type, (unsigned)game.tiles[i].removed);
            assert(game.tiles[i].type < GAME_FACES && !game.tiles[i].removed);
            assert(game.tiles[i].y >= 48);
            assert((unsigned)game.tiles[i].y + GAME_DRAW_HEIGHT <= 192);
            counts[game.tiles[i].type]++;
            changed |= previous[i] != game.tiles[i].type;
            previous[i] = game.tiles[i].type;
        }
        assert(changed);
        for (unsigned i = 0; i < GAME_FACES; i++)
            assert(counts[i] == (i < 34 ? 4 : 1));
        game_new(&game, seeds[s], GAME_PYRAMID);
        assert(!memcmp(initial, game.tiles, sizeof(initial)));
        replay_deal();
        assert(!game.remaining && game.history_count == 72);
        while (game.history_count)
            assert(game_undo(&game, &first, &second));
        assert(game.remaining == GAME_TILES);
        assert(!memcmp(initial, game.tiles, sizeof(initial)));
        assert(game_find_pair(&game, &first, &second));
        assert(game_remove(&game, first, second));
        game_restart(&game);
        assert(game.remaining == GAME_TILES && !game.history_count);
        assert(!memcmp(initial, game.tiles, sizeof(initial)));
    }

    assert(c64os_key(ACTION_NEW));
    memcpy(initial, game.tiles, sizeof(initial));
    assert(c64os_key(ACTION_HINT));
    first = hint_first;
    second = hint_second;
    choose_tile(first);
    choose_tile(second);
    assert(c64os_key(ACTION_HINT));
    assert(c64os_key(ACTION_RESTART));
    assert(!memcmp(initial, game.tiles, sizeof(initial)));
    assert(game.remaining == GAME_TILES && !game.history_count);
    assert(cursor == GAME_NONE && selected == GAME_NONE);
    assert(hint_first == GAME_NONE && hint_second == GAME_NONE);
    check_reference();
    assert(c64os_key(ACTION_HINT));
    first = hint_first;
    second = hint_second;
    choose_tile(first);
    choose_tile(second);
    assert(game.history_count == 1);
    assert(c64os_key(ACTION_NEW));
    assert(memcmp(initial, game.tiles, sizeof(initial)));
    assert(game.remaining == GAME_TILES && !game.history_count);
    assert(cursor == GAME_NONE && selected == GAME_NONE);
    assert(hint_first == GAME_NONE && hint_second == GAME_NONE);
    check_reference();
}

/**
 * @brief Check that flowers and seasons match only within their group.
 *
 * Verifies game_match() for every face pair, then that hints, choosing
 * and undo work for two flowers and two seasons, while a flower and a
 * season cannot be removed.
 */
static void check_bonus_matching(void)
{
    unsigned char first, second;
    for (unsigned a = 0; a < GAME_FACES; a++)
        for (unsigned b = 0; b < GAME_FACES; b++) {
            bool expected = a == b || (a >= 34 && a < 38 && b >= 34 && b < 38) ||
                            (a >= 38 && b >= 38);
            assert(game_match(a, b) == expected);
        }
    assert(!game_match(GAME_NONE, GAME_NONE));
    for (unsigned group = 0; group < 3; group++) {
        fixed_deal();
        for (unsigned i = 0; i < GAME_TILES; i++)
            game.tiles[i].removed = true;
        game.tiles[0].removed = game.tiles[11].removed = false;
        game.remaining = 2;
        game.tiles[0].type = group == 1 ? GAME_SEASONS : GAME_FLOWERS;
        game.tiles[11].type = group == 0 ? GAME_FLOWERS + 3 : GAME_SEASONS + 3;
        cursor = selected = hint_first = hint_second = GAME_NONE;
        notice = "CHOOSE MATCHING TILE";
        render_bitmap();
        if (group == 2) {
            assert(!game_find_pair(&game, &first, &second));
            assert(!game_remove(&game, 0, 11));
            choose_tile(0);
            choose_tile(11);
            assert(game.remaining == 2 && selected == 0 && !game.history_count);
        } else {
            assert(c64os_key(ACTION_HINT));
            assert(hint_first == 0 && hint_second == 11);
            choose_tile(0);
            choose_tile(11);
            assert(!game.remaining && game.history_count == 1);
            check_reference();
            assert(c64os_key(ACTION_UNDO));
            assert(game.remaining == 2 && !game.history_count);
            assert(game.tiles[0].type != game.tiles[11].type);
        }
        check_reference();
    }
}

/**
 * @brief Check a tile half a row offset blocking two tiles beside it.
 *
 * A left tile straddling two rows blocks both; removing it frees them and
 * its partial redraw erases its edge pixels.
 */
static void check_staggered_sides(void)
{
    for (unsigned i = 0; i < GAME_TILES; i++)
        game.tiles[i].removed = true;
    game.tiles[0] = (struct GameTile){35, 99, 0, GAME_DOTS, false};
    game.tiles[1] = (struct GameTile){54, 99, 0, GAME_DOTS, false};
    game.tiles[2] = (struct GameTile){16, 107, 0, GAME_DOTS, false};
    game.tiles[3] = (struct GameTile){35, 117, 0, GAME_DOTS, false};
    game.tiles[4] = (struct GameTile){54, 117, 0, GAME_DOTS, false};
    assert(!game_free(&game, 0) && !game_free(&game, 3));
    cursor = selected = hint_first = hint_second = GAME_NONE;
    render_bitmap();
    assert(bitmap_pixel(36, 115));
    assert(bitmap_pixel(36, 118));
    game.tiles[2].removed = true;
    redraw_tile_area(2);
    check_reference();
    assert(game_free(&game, 0) && game_free(&game, 3));
    assert(!bitmap_pixel(36, 115) && !bitmap_pixel(36, 118));
}

/**
 * @brief Remove a free matching pair, optionally through the UI.
 *
 * @param a First tile index.
 * @param b Second tile index.
 * @param draw true to choose both tiles with choose_tile() and verify the
 *             redraws, false to call game_remove() directly.
 */
static void turtle_take(unsigned char a, unsigned char b, bool draw)
{
    assert(game_free(&game, a) && game_free(&game, b));
    assert(game_match(game.tiles[a].type, game.tiles[b].type));
    if (draw) {
        choose_tile(a);
        check_reference();
        choose_tile(b);
        check_reference();
    } else
        assert(game_remove(&game, a, b));
}

/**
 * @brief Check the Turtle layout and switching between layouts.
 *
 * Verifies the layout menu states, per-layer tile counts, face counts,
 * on-screen placement, few mirrored matching pairs, reproducible and
 * solvable deals, freeness of key tiles, drawing a full solution and
 * undoing it, Restart, switching to Pyramid via the menu, and that
 * c64os_init() starts in Turtle.
 */
static void check_turtle(void)
{
    static struct GameTile initial[GAME_TILES];
    static struct GamePair solution[GAME_TILES / 2];
    static const unsigned short seeds[] = {0, 1, 2, 255, 256, 32768, 65535};
    static const unsigned char expected_layers[] = {87, 36, 16, 4, 1};
    unsigned char a, b;
    bool handled;
    assert(c64os_key(ACTION_TURTLE));
    assert(layout == GAME_TURTLE);
    assert(c64os_msgcmd(MC_MENQ, ACTION_TURTLE, &handled) == MNU_SEL && handled);
    assert(c64os_msgcmd(MC_MENQ, ACTION_PYRAMID, &handled) == MNU_ENABLED);
    for (unsigned s = 0; s < sizeof(seeds) / sizeof(seeds[0]); s++) {
        unsigned char counts[GAME_FACES] = {0}, layers[5] = {0};
        bool draw = s == 0;
        game_new(&game, seeds[s], GAME_TURTLE);
        memcpy(initial, game.tiles, sizeof(initial));
        for (unsigned i = 0; i < GAME_TILES; i++) {
            const struct GameTile *t = &game.tiles[i];
            assert(t->type < GAME_FACES && t->z < 5);
            assert(t->x >= 16 && t->x + GAME_DRAW_WIDTH <= 304);
            assert(t->y >= 48 && t->y + GAME_DRAW_HEIGHT <= 192);
            counts[t->type]++;
            layers[t->z]++;
        }
        assert(!memcmp(layers, expected_layers, sizeof(layers)));
        for (unsigned i = 0; i < GAME_FACES; i++)
            assert(counts[i] == (i < 34 ? 4 : 1));
        {
            unsigned mirrored = 0;
            for (unsigned i = 0; i < GAME_TILES; i++) {
                unsigned left = game.tiles[i].x, right = left;
                for (unsigned j = 0; j < GAME_TILES; j++)
                    if (game.tiles[j].z == game.tiles[i].z &&
                        game.tiles[j].y == game.tiles[i].y) {
                        if (game.tiles[j].x < left)
                            left = game.tiles[j].x;
                        if (game.tiles[j].x > right)
                            right = game.tiles[j].x;
                    }
                for (unsigned j = i + 1; j < GAME_TILES; j++)
                    if (game.tiles[j].z == game.tiles[i].z &&
                        game.tiles[j].y == game.tiles[i].y &&
                        game.tiles[i].x + game.tiles[j].x == left + right &&
                        game_match(game.tiles[i].type, game.tiles[j].type))
                        mirrored++;
            }
            assert(mirrored < 36);
        }
        game_new(&game, seeds[s], GAME_TURTLE);
        assert(!memcmp(initial, game.tiles, sizeof(initial)));
        cursor = selected = hint_first = hint_second = GAME_NONE;
        notice = "CHOOSE MATCHING TILE";
        render_bitmap();
        assert(game_free(&game, 143) && game_free(&game, 42));
        assert(!game_free(&game, 139) && !game_free(&game, 140));
        assert(!game_free(&game, 141) && !game_free(&game, 142));
        assert(game.tiles[7].y + GAME_FACE_HEIGHT - game.tiles[91].y >= 8);
        assert(!game_free(&game, 7));
        assert(game_hit(&game, 290, 115) == 44);
        replay_deal();
        assert(!game.remaining && game.history_count == 72);
        if (draw) {
            memcpy(solution, game.history, sizeof(solution));
            game_restart(&game);
            render_bitmap();
            for (unsigned i = 0; i < GAME_TILES / 2; i++)
                turtle_take(solution[i].first, solution[i].second, true);
        }
        while (game.history_count) {
            if (draw) {
                assert(c64os_key(ACTION_UNDO));
                check_reference();
            } else
                assert(game_undo(&game, &a, &b));
        }
        assert(game.remaining == 144);
        assert(!memcmp(initial, game.tiles, sizeof(initial)));
    }
    assert(c64os_key(ACTION_NEW));
    memcpy(initial, game.tiles, sizeof(initial));
    assert(c64os_key(ACTION_HINT));
    turtle_take(hint_first, hint_second, true);
    assert(c64os_key(ACTION_RESTART));
    assert(layout == GAME_TURTLE && !game.history_count && game.remaining == 144);
    assert(!memcmp(initial, game.tiles, sizeof(initial)));
    check_reference();
    assert(c64os_msgcmd(MC_MNU, ACTION_PYRAMID, &handled) == 0 && handled);
    assert(layout == GAME_PYRAMID && game.remaining == 144 && !game.history_count);
    assert(c64os_msgcmd(MC_MENQ, ACTION_PYRAMID, &handled) == MNU_SEL);
    assert(game.tiles[0].x == 44 && game.tiles[143].z == 3);
    check_reference();
    assert(c64os_key(ACTION_NEW));
    assert(layout == GAME_PYRAMID && game.tiles[143].z == 3);
    c64os_init();
    assert(layout == GAME_TURTLE && game.tiles[143].z == 4);
}

/**
 * @brief Check every tile face's graphics at every pixel alignment.
 *
 * Verifies faces are distinct, non-empty and within their width, that
 * each drawn tile matches its face data plus border and shadow pixel by
 * pixel, a few face-specific features and the symmetry of the white
 * dragon, highlight redraws, and drawing clipped to one character cell.
 */
static void check_tile_faces(void)
{
    fixed_deal();
    for (unsigned i = 0; i < GAME_TILES; i++)
        game.tiles[i].removed = true;
    game.tiles[0].removed = false;
    game.tiles[0].y = 40;
    for (unsigned type = 0; type < GAME_FACES; type++) {
        unsigned char ink = 0;
        for (unsigned other = 0; other < type; other++)
            assert(memcmp(tile_faces[type], tile_faces[other], sizeof(tile_faces[type])));
        for (unsigned row = 0; row < GAME_FACE_HEIGHT - 2; row++) {
            assert(!(tile_faces[type][row][2] & 0x3f));
            for (unsigned byte = 0; byte < 3; byte++)
                ink |= tile_faces[type][row][byte];
        }
        assert(ink);
        game.tiles[0].type = type;
        for (unsigned shift = 0; shift < 8; shift++) {
            game.tiles[0].x = 40 + shift;
            cursor = selected = hint_first = hint_second = GAME_NONE;
            render_bitmap();
            if (type >= GAME_EAST && type <= GAME_NORTH)
                for (unsigned x = 4; x < 15; x++) {
                    unsigned sx = game.tiles[0].x + x;
                    unsigned sy = game.tiles[0].y + 3;
                    assert((unsigned char)bitmap[pixel_offset(sx, sy)] & (0x80 >> (sx & 7)));
                }
            if (type >= GAME_FLOWERS)
                for (unsigned y = 2; y <= 6; y++)
                    assert(bitmap_pixel(game.tiles[0].x + 1, game.tiles[0].y + y));
            if (type == GAME_BAMBOO + 2 || type == GAME_BAMBOO + 4)
                for (unsigned x = 2; x < GAME_FACE_WIDTH - 2; x++)
                    assert(bitmap_pixel(game.tiles[0].x + x,
                                        game.tiles[0].y + GAME_FACE_HEIGHT - 2));
            for (unsigned y = 0; y < GAME_DRAW_HEIGHT; y++) {
                unsigned long expected_bits = 0;
                if (y > 0 && y < GAME_FACE_HEIGHT - 1) {
                    expected_bits = (unsigned long)tile_faces[type][y - 1][0] << 16;
                    expected_bits |= (unsigned long)tile_faces[type][y - 1][1] << 8;
                    expected_bits |= tile_faces[type][y - 1][2];
                    expected_bits = 0x7fffe0UL ^ (expected_bits >> 1);
                }
                if (y == 1 || y == GAME_FACE_HEIGHT - 2)
                    expected_bits &= ~0x400020UL;
                if (y > 1 && y < GAME_FACE_HEIGHT)
                    expected_bits |= 0x08;
                if (y == GAME_FACE_HEIGHT)
                    expected_bits = 0x3ffff8UL;
                for (unsigned x = 0; x < GAME_DRAW_WIDTH; x++) {
                    unsigned sx = game.tiles[0].x + x, sy = game.tiles[0].y + y;
                    bool actual = ((unsigned char)bitmap[pixel_offset(sx, sy)] &
                                   (0x80 >> (sx & 7))) != 0;
                    bool expected = (expected_bits & (0x800000UL >> x)) != 0;
                    if (actual != expected)
                        printf("Face %u shift %u pixel %u,%u: got %u expected %u\n",
                               type, shift, x, y, (unsigned)actual, (unsigned)expected);
                    assert(actual == expected);
                    if (type == GAME_WHITE && x < GAME_FACE_WIDTH && y < GAME_FACE_HEIGHT) {
                        assert(actual == bitmap_pixel(game.tiles[0].x + GAME_FACE_WIDTH - 1 - x, sy));
                        assert(actual == bitmap_pixel(sx, game.tiles[0].y + GAME_FACE_HEIGHT - 1 - y));
                    }
                }
            }
            move_highlights(0, 0);
            check_reference();
            move_highlights(GAME_NONE, GAME_NONE);
            check_reference();
            if (shift == 7) {
                clip_left = 7;
                clip_right = 8;
                clip_top = 40;
                clip_bottom = 48;
                memset(bitmap + 5 * 320 + 7 * 8, 0, 8);
                draw_tiles();
                clip_left = clip_top = 0;
                clip_right = 40;
                clip_bottom = 200;
                check_reference();
            }
        }
    }
}

/**
 * @brief Check that following hints always clears the board.
 *
 * Following game_hint clears every deal. After some arbitrary (greedy)
 * first moves, a hint that still reports the repaired solution as valid
 * must also lead to a clear board. game_hint must leave the board as it
 * found it.
 */
static void check_solution_hints(void)
{
    static struct GameTile before[GAME_TILES];
    unsigned char first, second;
    unsigned off = 0, recovered = 0;
    for (unsigned char shape = 0; shape < 2; shape++)
        for (unsigned seed = 1; seed <= 24; seed++) {
            unsigned detour = seed % 6;
            game_new(&game, seed, shape);
            for (unsigned k = 0; k < detour && game_find_pair(&game, &first, &second); k++)
                assert(game_remove(&game, first, second));
            memcpy(before, game.tiles, sizeof(before));
            if (!game_hint(&game, &first, &second)) {
                assert(!memcmp(before, game.tiles, sizeof(before)));
                assert(detour);
                off++;
                while (game.history_count)
                    assert(game_undo(&game, &first, &second));
                assert(game_hint(&game, &first, &second));
                continue;
            }
            recovered += detour != 0;
            while (game.remaining) {
                memcpy(before, game.tiles, sizeof(before));
                assert(game_hint(&game, &first, &second));
                assert(!memcmp(before, game.tiles, sizeof(before)));
                assert(first != GAME_NONE && second != GAME_NONE);
                assert(game_remove(&game, first, second));
            }
            assert(game_hint(&game, &first, &second) && first == GAME_NONE);
        }
    assert(recovered > 0);
    (void)off;
}

/**
 * @brief Ask game_hint() for a pair and take it through choose_tile().
 *
 * The tests have no jiffy clock (SHANGHAI_NO_CLOCK): every pair is instant
 * (30 points) and the clear bonus is 1000 + 3600. Undo costs 80, a hint
 * 100 or half the score, and the clear bonus is given once per deal. N and
 * D reset the score.
 */
static void play_hint_pair(void)
{
    unsigned char first, second;
    assert(game_hint(&game, &first, &second) && first != GAME_NONE);
    choose_tile(first);
    choose_tile(second);
}

/**
 * @brief Check the score for pairs, undo, hints, clearing and restart.
 *
 * Uses the scoring rules described at play_hint_pair().
 */
static void check_scoring(void)
{
    unsigned char first, second;
    assert(c64os_key(ACTION_NEW));
    assert(score == 0);
    play_hint_pair();
    assert(score == 30 && game.history_count == 1);
    assert(c64os_key(ACTION_UNDO));
    assert(score == 0);
    play_hint_pair();
    play_hint_pair();
    assert(score == 60);
    assert(c64os_key(ACTION_HINT) && hint_first != GAME_NONE);
    assert(score == 30);
    while (game.remaining)
        play_hint_pair();
    assert(score == 6730);   /* 30 + 70 * 30 + 1000 + 3600 */
    assert(c64os_key(ACTION_UNDO));
    assert(score == 6730 - 80);
    play_hint_pair();       /* no second clear bonus */
    assert(!game.remaining && score == 6730 - 50);
    assert(c64os_key(ACTION_HINT));       /* nothing to show: free */
    assert(score == 6730 - 50);
    assert(game_undo(&game, &first, &second));
    assert(c64os_key(ACTION_HINT) && score == 6730 - 150);
    assert(c64os_key(ACTION_RESTART));
    assert(score == 0);
}

/**
 * @brief Run all checks, then solve the fixed deal through the UI.
 *
 * After the individual checks, verifies choosing blocked and mismatched
 * tiles, highlighting every tile, a complete known solution with Next,
 * the win notice and that undoing every pair restores the full board.
 *
 * @return 0 on success (failed assertions abort the program).
 */
int main(void)
{
    unsigned char i;
    unsigned pairs = 0;
    check_rules();
    available = prepared = true;
    check_victory();
    check_corner_removals();
    check_deselection();
    check_tile_edges();
    check_exposed_corners();
    check_undo_and_hints();
    check_bonus_matching();
    check_tile_faces();
    check_random_deals();
    check_solution_hints();
    check_scoring();
    check_deal_shapes(GAME_PYRAMID);
    check_deal_shapes(GAME_TURTLE);
    check_staggered_sides();
    check_turtle();
    fixed_deal();
    cursor = selected = GAME_NONE;
    notice = "CHOOSE MATCHING TILE";
    render_bitmap();
    choose_tile(1);
    assert(selected == GAME_NONE);
    {
        unsigned char a = game_next(&game, GAME_NONE);
        unsigned char b = game_next(&game, a);
        while (game_match(game.tiles[a].type, game.tiles[b].type))
            b = game_next(&game, b);
        choose_tile(a);
        choose_tile(b);
        assert(selected == a && cursor == a && game.remaining == 144);
        check_reference();
        choose_tile(a);
        assert(selected == GAME_NONE && cursor == GAME_NONE);
        check_reference();
        choose_tile(GAME_NONE);
        assert(selected == GAME_NONE && cursor == GAME_NONE);
        check_reference();
    }
    for (i = 0; i < GAME_TILES; i++) {
        move_highlights(i, GAME_NONE);
        check_reference();
    }
    move_highlights(GAME_NONE, GAME_NONE);
    /* A complete known solution: peel row ends, highest layer first. */
    for (int z = 3; z >= 0; z--) {
        static const unsigned char start[] = {0, 96, 128, 140};
        static const unsigned char width[] = {12, 8, 4, 2};
        static const unsigned char height[] = {8, 4, 3, 2};
        for (unsigned y = 0; y < height[z]; y++)
            for (unsigned x = 0; x < width[z] / 2; x++) {
                unsigned char a = start[z] + y * width[z] + x;
                unsigned char b = start[z] + y * width[z] + width[z] - 1 - x;
                assert(game_free(&game, a) && game_free(&game, b));
                assert(game_has_pair(&game));
                assert(game_hit(&game, game.tiles[a].x + 8, game.tiles[a].y + 8) == a);
                choose_tile(a);
                assert(selected == a);
                check_reference();
                choose_tile(b);
                assert(game.tiles[a].removed && game.tiles[b].removed);
                assert(selected == GAME_NONE && cursor == GAME_NONE);
                assert(game.remaining == GAME_TILES - 2 * ++pairs);
                check_reference();
                if (game.remaining) {
                    assert(c64os_key(ACTION_NEXT));
                    assert(game_free(&game, cursor));
                    check_reference();
                }
            }
        }
    assert(pairs == 72 && game.remaining == 0);
    assert(!game_has_pair(&game));
    assert(game_next(&game, cursor) == GAME_NONE);
#ifdef OSCAR_NATIVE_ALL
    assert(!strcmp(notice, p"YOU WIN! D NEW N RESTART"));
#else
    assert(!strcmp(notice, "YOU WIN! D NEW N RESTART"));
#endif
    assert(game.history_count == 72);
    assert(c64os_key(ACTION_HINT));
    assert(hint_first == GAME_NONE && hint_second == GAME_NONE);
    check_reference();
    for (unsigned i = 0; i < 72; i++) {
        assert(c64os_key(ACTION_UNDO));
        assert(game.remaining == (i + 1) * 2);
        assert(game.history_count == 71 - i);
        assert(selected == GAME_NONE && cursor == GAME_NONE);
        check_reference();
    }
    assert(c64os_key(ACTION_UNDO));
    assert(game.remaining == 144 && !game.history_count);
    check_reference();
    game_restart(&game);
    assert(game.remaining == 144);
    puts("PASS: Turtle/Pyramid, 42 faces, solvable deals, hints, undo, rendering");
    return 0;
}
