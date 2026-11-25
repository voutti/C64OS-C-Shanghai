#include <stdbool.h>
#include <stdio.h>
#include <assert.h>
#ifdef OSCAR_NATIVE_ALL
#include <stdlib.h>
#pragma heapsize(0)
#pragma stacksize(512)
#undef assert
#define assert(condition) ((condition) ? (void)0 : test_fail(__LINE__))
static void test_fail(unsigned line)
{
    printf("Assertion failed at line %u\n", line);
    exit(-1);
}
#endif
/* Ignore Oscar64's PETSCII literal prefix in this host-side test. */
#define p
#include "../main.c"
#include "../game.c"
#undef p

static unsigned uploads;
void os_layerpush(struct C64OSLayer *p) {}
void os_markredraw(char i) {}
void os_quitapp(void) {}
bool os_gfx_load(void) { return true; }
void os_gfx_unload(void) {}
void os_gfx_set(const struct C64OSGfxCtx *p) {}
void os_gfx_flags(char f) {}
void os_gfx_bitmap(const char *p) { uploads++; }
void os_alert(void) {}
void c64os_clear_text(char c, char f) {}
void c64os_put_text(char r, char c, char color, const char *s) {}
char c64os_scrcode(char c) { return c & 63; }
void c64os_draw_thunk(void) {}
void c64os_kprnt_thunk(void) {}
void c64os_mouse_thunk(void) {}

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
    game_new(&game, 1);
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

static void check_rules(void)
{
    unsigned char i;
    fixed_deal();
    for (i = 0; i < GAME_TILES; i++)
        game.tiles[i].removed = true;
    game.tiles[0] = (struct GameTile){32, 38, 0, 0, false};
    game.tiles[1] = (struct GameTile){50, 38, 0, 0, false};
    game.tiles[2] = (struct GameTile){68, 38, 0, 1, false};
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
    game.tiles[2].removed = true;
    assert(game_free(&game, 1));
    assert(game_remove(&game, 0, 1));
    assert(!game_remove(&game, 0, 1));
    assert(game_next(&game, GAME_NONE) == GAME_NONE);
    assert(!game_has_pair(&game));
}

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

/* Independently find a solution using the public rules, not the deal PRNG. */
static bool take_forced_pair(unsigned char z)
{
    unsigned char first[36], second[36];
    bool blocked[36];
    memset(first, GAME_NONE, sizeof(first));
    memset(second, GAME_NONE, sizeof(second));
    memset(blocked, 0, sizeof(blocked));
    for (unsigned i = 0; i < GAME_TILES; i++)
        if (game.tiles[i].z == z && !game.tiles[i].removed) {
            unsigned char type = game.tiles[i].type;
            unsigned char group = type >= 38 ? 35 : type >= 34 ? 34 : type;
            if (!game_free(&game, i))
                blocked[group] = true;
            else if (first[group] == GAME_NONE)
                first[group] = i;
            else
                second[group] = i;
        }
    for (unsigned i = 0; i < 36; i++)
        if (!blocked[i] && second[i] != GAME_NONE) {
            assert(game_remove(&game, first[i], second[i]));
            return true;
        }
    return false;
}

static void solve_layer(unsigned char z)
{
    unsigned char a = 0, b = 1, start = game.history_count;
    bool forced[72];
    unsigned long attempts = 0;
    for (;;) {
        bool removed = false, remaining = false;
        assert(++attempts < 100000UL);
        /* When every remaining tile of a kind is free, clearing it is safe.
         * Do not enumerate permutations of these commuting removals. */
        if (a == 0 && b == 1 && take_forced_pair(z)) {
            forced[game.history_count - 1] = true;
            continue;
        }
        for (; a < GAME_TILES && !removed; a++, b = a + 1)
            if (game.tiles[a].z == z && game_free(&game, a))
                for (; b < GAME_TILES; b++)
                    if (game.tiles[b].z == z && game_remove(&game, a, b)) {
                        removed = true;
                        break;
                    }
        if (removed) {
            forced[game.history_count - 1] = false;
            a = 0;
            b = 1;
            continue;
        }
        for (unsigned i = 0; i < GAME_TILES; i++)
            if (game.tiles[i].z == z && !game.tiles[i].removed)
                remaining = true;
        if (!remaining)
            return;
        do {
            assert(game.history_count > start);
            assert(game_undo(&game, &a, &b));
        } while (forced[game.history_count]);
        b++;
    }
}

static void check_random_deals(void)
{
    static struct GameTile initial[GAME_TILES];
    static unsigned char previous[GAME_TILES];
    static const unsigned short seeds[] = {0, 1, 2, 255, 256, 32768, 65535};
    unsigned char first, second;
    for (unsigned s = 0; s < sizeof(seeds) / sizeof(seeds[0]); s++) {
        unsigned char counts[GAME_FACES] = {0};
        bool changed = false;
        game_new(&game, seeds[s]);
        assert(game.remaining == GAME_TILES && !game.history_count);
        memcpy(initial, game.tiles, sizeof(initial));
        for (unsigned i = 0; i < GAME_TILES; i++) {
            if (game.tiles[i].type >= GAME_FACES || game.tiles[i].removed)
                printf("Seed %u tile %u: face %u removed %u\n", (unsigned)seeds[s], i,
                       (unsigned)game.tiles[i].type, (unsigned)game.tiles[i].removed);
            assert(game.tiles[i].type < GAME_FACES && !game.tiles[i].removed);
            counts[game.tiles[i].type]++;
            changed |= previous[i] != game.tiles[i].type;
            previous[i] = game.tiles[i].type;
        }
        assert(changed);
        for (unsigned i = 0; i < GAME_FACES; i++)
            assert(counts[i] == (i < 34 ? 4 : 1));
        game_new(&game, seeds[s]);
        assert(!memcmp(initial, game.tiles, sizeof(initial)));
        for (int z = 3; z >= 0; z--)
            solve_layer(z);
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

static void check_tile_faces(void)
{
    fixed_deal();
    for (unsigned i = 0; i < GAME_TILES; i++)
        game.tiles[i].removed = true;
    game.tiles[0].removed = false;
    game.tiles[0].y = 40;
    for (unsigned type = 0; type < GAME_FACES; type++) {
        unsigned ink = 0;
        for (unsigned other = 0; other < type; other++)
            assert(memcmp(tile_faces[type], tile_faces[other], sizeof(tile_faces[type])));
        for (unsigned row = 0; row < 14; row++) {
            assert(!(tile_faces[type][row] & 0xc000));
            ink |= tile_faces[type][row];
        }
        assert(ink);
        game.tiles[0].type = type;
        for (unsigned shift = 0; shift < 8; shift++) {
            game.tiles[0].x = 40 + shift;
            cursor = selected = hint_first = hint_second = GAME_NONE;
            render_bitmap();
            if (type >= GAME_EAST && type <= GAME_NORTH)
                for (unsigned x = 4; x < 12; x++) {
                    unsigned sx = game.tiles[0].x + x;
                    unsigned sy = game.tiles[0].y + 3;
                    assert((unsigned char)bitmap[pixel_offset(sx, sy)] & (0x80 >> (sx & 7)));
                }
            for (unsigned y = 0; y < 16; y++) {
                unsigned expected_bits = 0;
                if (y > 0 && y < 15)
                    expected_bits = 0x7ffe ^ (tile_faces[type][y - 1] << 1);
                for (unsigned x = 0; x < 16; x++) {
                    unsigned sx = game.tiles[0].x + x, sy = game.tiles[0].y + y;
                    bool actual = ((unsigned char)bitmap[pixel_offset(sx, sy)] &
                                   (0x80 >> (sx & 7))) != 0;
                    bool expected = (expected_bits & (0x8000u >> x)) != 0;
                    if (actual != expected)
                        printf("Face %u shift %u pixel %u,%u: got %u expected %u\n",
                               type, shift, x, y, (unsigned)actual, (unsigned)expected);
                    assert(actual == expected);
                }
            }
            move_highlights(0, 0);
            check_reference();
            move_highlights(GAME_NONE, GAME_NONE);
            check_reference();
        }
    }
}

int main(void)
{
    unsigned char i;
    unsigned pairs = 0;
    check_rules();
    available = prepared = true;
    for (unsigned i = 0; i < sizeof(font); i++)
        font[i] = i * 31;
    check_corner_removals();
    check_deselection();
    check_undo_and_hints();
    check_bonus_matching();
    check_tile_faces();
    check_random_deals();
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
        assert(selected == a && cursor == b && game.remaining == 144);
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
    puts("PASS: 42 faces, standard inventory/matching, solvable deals, hints, undo, rendering");
    return 0;
}
