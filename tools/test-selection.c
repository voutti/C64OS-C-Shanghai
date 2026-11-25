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
    unsigned char index = 0;
    game_new(&game, 1);
    for (unsigned z = 0; z < 4; z++)
        for (unsigned y = 0; y < heights[z]; y++)
            for (unsigned x = 0; x < widths[z]; x++) {
                unsigned pair = x < widths[z] / 2 ? x : widths[z] - 1 - x;
                game.tiles[index++].type = (y * (widths[z] / 2) + pair + z) % 6;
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
        assert(game.tiles[first].type == game.tiles[second].type);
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
    game.tiles[11].type = (game.tiles[0].type + 1) % 6;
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
static void solve_layer(unsigned char z)
{
    unsigned char a = 0, b = 1, start = game.history_count;
    unsigned long attempts = 0;
    for (;;) {
        bool removed = false, remaining = false;
        assert(++attempts < 100000UL);
        for (; a < GAME_TILES && !removed; a++, b = a + 1)
            if (game.tiles[a].z == z && game_free(&game, a))
                for (; b < GAME_TILES; b++)
                    if (game.tiles[b].z == z && game_remove(&game, a, b)) {
                        removed = true;
                        break;
                    }
        if (removed) {
            a = 0;
            b = 1;
            continue;
        }
        for (unsigned i = 0; i < GAME_TILES; i++)
            if (game.tiles[i].z == z && !game.tiles[i].removed)
                remaining = true;
        if (!remaining)
            return;
        assert(game.history_count > start);
        assert(game_undo(&game, &a, &b));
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
        unsigned char counts[6] = {0};
        bool changed = false;
        game_new(&game, seeds[s]);
        assert(game.remaining == GAME_TILES && !game.history_count);
        memcpy(initial, game.tiles, sizeof(initial));
        for (unsigned i = 0; i < GAME_TILES; i++) {
            assert(game.tiles[i].type < 6 && !game.tiles[i].removed);
            counts[game.tiles[i].type]++;
            changed |= previous[i] != game.tiles[i].type;
            previous[i] = game.tiles[i].type;
        }
        assert(changed);
        for (unsigned i = 0; i < 6; i++)
            assert(counts[i] == 24);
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
        while (game.tiles[a].type == game.tiles[b].type)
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
    puts("PASS: solvable seeded deals, restart, rules, hints, 72 undos, and rendering");
    return 0;
}
