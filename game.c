#include "game.h"

/* 16-bit xorshift (7, 9, 8): full 65535 period, no multiply. The state must
 * never be zero; deal_seed_state guarantees that. */
static unsigned char deal_random(unsigned short *seed, unsigned char limit)
{
    unsigned short s = *seed;
    s ^= s << 7;
    s ^= s >> 9;
    s ^= s << 8;
    *seed = s;
    return (unsigned char)(s >> 8) % limit;
}

/* Scramble the user seed so neighbouring seeds (D increments it) start from
 * unrelated states. */
static unsigned short deal_seed_state(unsigned short seed)
{
    unsigned char i;
    seed = (unsigned short)(seed * 40503u + 0x9e37u);
    seed ^= seed >> 7;
    if (!seed)
        seed = 0xace1;
    for (i = 0; i < 4; i++)
        deal_random(&seed, 1);
    return seed;
}

void game_restart(struct Game *game)
{
    unsigned char i;
    for (i = 0; i < GAME_TILES; i++)
        game->tiles[i].removed = false;
    game->remaining = GAME_TILES;
    game->history_count = 0;
}

/* Layout builders place tiles in order; dealing sets their faces and
 * game_restart clears their removed flags. */
static unsigned char tile_index;

static void put_tile(struct Game *game, unsigned x, unsigned char y, unsigned char z)
{
    struct GameTile *tile = &game->tiles[tile_index++];
    tile->x = x;
    tile->y = y;
    tile->z = z;
}

static void pyramid_tiles(struct Game *game)
{
    static const unsigned char widths[] = {12, 8, 4, 2};
    static const unsigned char heights[] = {8, 4, 3, 2};
    static const unsigned char left[] = {44, 88, 132, 155};
    static const unsigned char top[] = {48, 78, 84, 87};
    unsigned char z, x, y;
    tile_index = 0;
    for (z = 0; z < 4; z++)
        for (y = 0; y < heights[z]; y++)
            for (x = 0; x < widths[z]; x++)
                put_tile(game, left[z] + x * GAME_PITCH_X, top[z] + y * GAME_PITCH_Y, z);
}

static void turtle_tiles(struct Game *game)
{
    static const unsigned char widths[] = {12, 8, 10, 12, 12, 10, 8, 12};
    unsigned char row, col, z;
    tile_index = 0;
    for (row = 0; row < 8; row++) {
        unsigned left = 35 + ((12 - widths[row]) / 2) * GAME_PITCH_X;
        if (row == 4) {
            put_tile(game, 16, 107, 0);
            put_tile(game, 263, 107, 0);
            put_tile(game, 282, 107, 0);
        }
        for (col = 0; col < widths[row]; col++)
            put_tile(game, left + col * GAME_PITCH_X, 48 + row * GAME_PITCH_Y, 0);
    }
    for (z = 1; z <= 3; z++) {
        unsigned char width = 8 - z * 2;
        for (row = 0; row < width; row++)
            for (col = 0; col < width; col++)
                put_tile(game, 73 + z * (GAME_PITCH_X + 3) + col * GAME_PITCH_X,
                         48 + z * (GAME_PITCH_Y - 7) + row * GAME_PITCH_Y, z);
    }
    put_tile(game, 151, 84, 4);
}

/* Dealing state, one byte per tile: unremoved side neighbours on the left
 * (bits 0-1) and right (bits 2-3), and tiles covering it from the layer
 * directly above (bits 4-7). Same geometry as game_free; each layer lies
 * within the footprint of the one below, so the layer above is enough. */
#define DEAL_LEFT  0x01
#define DEAL_RIGHT 0x04
#define DEAL_COVER 0x10
#define DEAL_GONE  0xff
static unsigned char deal_state[GAME_TILES + 2];  /* + spare hint pair */
static unsigned char deal_layer[7];   /* first tile index of each layer */

static unsigned char deal_list[GAME_TILES];  /* free, still unpaired tiles */
static unsigned char deal_count;

static bool deal_free(unsigned char state)
{
    return state < DEAL_COVER && (!(state & 0x03) || !(state & 0x0c));
}

/* Remove a constraint from tile j; list it once it becomes free. Tiles only
 * ever become more free while dealing, so each tile is listed at most once. */
static void deal_release(unsigned char j, unsigned char amount)
{
    unsigned char before = deal_state[j];
    if (before == DEAL_GONE)
        return;
    deal_state[j] = before - amount;
    if (!deal_free(before) && deal_free(deal_state[j]))
        deal_list[deal_count++] = j;
}

/* Tiles are sorted by layer, then row (y). Visit the tiles of the layer below
 * tile g that it covers, starting the scan at index from, and either count
 * the cover (init) or release it. Returns the first index whose row reaches
 * g's top edge, so callers walking g in sorted order can resume there. */
static unsigned char deal_cover(const struct GameTile *tiles, unsigned char g,
                                unsigned char from, bool init)
{
    const struct GameTile *t = &tiles[g];
    const struct GameTile *o = &tiles[from];
    unsigned char end = deal_layer[t->z], j = from, first;
    unsigned char top = t->y, bottom = top + GAME_FACE_HEIGHT;
    unsigned left = t->x - (GAME_FACE_WIDTH - 1), right = t->x + GAME_FACE_WIDTH;
    while (j < end && (unsigned char)(o->y + GAME_FACE_HEIGHT) <= top) {
        j++;
        o++;
    }
    first = j;
    for (; j < end && o->y < bottom; j++, o++)
        if (o->x >= left && o->x < right) {   /* x ranges overlap */
            if (init)
                deal_state[j] += DEAL_COVER;
            else
                deal_release(j, DEAL_COVER);
        }
    return first;
}

static void deal_pair(struct Game *game, unsigned char first, unsigned char second,
                      unsigned char type)
{
    game->tiles[first].type = type;
    game->tiles[second].type = type + (type >= GAME_FLOWERS ? 1 : 0);
}

/* Deal by playing the game backwards: on the complete layout, repeatedly
 * take two random tiles that are free under the game's rules and give them a
 * matching pair. The removal order is a guaranteed solution, so every deal is
 * solvable, while pairs can sit anywhere: across rows, layers and ears. The
 * order is left in game->history (history_count stays 0). If fewer than two
 * tiles are free before the board is empty, deal again. */
static bool deal_layout(struct Game *game, const unsigned char *types, unsigned short *seed)
{
    const struct GameTile *tiles = game->tiles;
    unsigned char i, j, pair, k, z = 0, below = 0;
    deal_layer[0] = 0;
    for (i = 0; i < GAME_TILES; i++) {
        deal_state[i] = 0;
        while (tiles[i].z > z)
            deal_layer[++z] = i;
    }
    while (z < 6)
        deal_layer[++z] = GAME_TILES;
    for (i = 0; i < GAME_TILES; i++) {
        const struct GameTile *t = &tiles[i], *o = t + 1;
        unsigned char end = deal_layer[t->z + 1];
        unsigned char band = t->y + GAME_PITCH_Y;
        unsigned tx = t->x;
        /* Side neighbours: later tiles of the same layer in this row band. */
        for (j = i + 1; j < end && o->y < band; j++, o++) {
            unsigned ox = o->x;
            if (tx + GAME_PITCH_X == ox) {
                deal_state[i] += DEAL_RIGHT;
                deal_state[j] += DEAL_LEFT;
            } else if (ox + GAME_PITCH_X == tx) {
                deal_state[i] += DEAL_LEFT;
                deal_state[j] += DEAL_RIGHT;
            }
        }
        if (t->z) {
            if (i == deal_layer[t->z])
                below = deal_layer[t->z - 1];
            below = deal_cover(tiles, i, below, true);
        }
    }
    deal_count = 0;
    for (i = 0; i < GAME_TILES; i++)
        if (deal_free(deal_state[i]))
            deal_list[deal_count++] = i;
    for (pair = 0; pair < GAME_TILES / 2; pair++) {
        unsigned char taken[2];
        if (deal_count < 2)
            return false;
        for (k = 0; k < 2; k++) {
            j = deal_random(seed, deal_count);
            taken[k] = deal_list[j];
            deal_list[j] = deal_list[--deal_count];
            deal_state[taken[k]] = DEAL_GONE;
        }
        deal_pair(game, taken[0], taken[1], types[pair]);
        game->history[pair].first = taken[0];
        game->history[pair].second = taken[1];
        for (k = 0; k < 2; k++) {
            unsigned char g = taken[k];
            const struct GameTile *t = &tiles[g], *o = t;
            unsigned char start = deal_layer[t->z], end = deal_layer[t->z + 1];
            unsigned char ty = t->y, band = ty + GAME_PITCH_Y;
            unsigned tx = t->x;
            /* Back up to the first tile of this row band, then walk it. */
            for (j = g; j > start && (unsigned char)(o[-1].y + GAME_PITCH_Y) > ty; j--)
                o--;
            for (; j < end && o->y < band; j++, o++) {
                unsigned ox = o->x;
                if (tx + GAME_PITCH_X == ox)
                    deal_release(j, DEAL_LEFT);
                else if (ox + GAME_PITCH_X == tx)
                    deal_release(j, DEAL_RIGHT);
            }
            if (t->z)
                deal_cover(tiles, g, deal_layer[t->z - 1], false);
        }
    }
    return true;
}

void game_new(struct Game *game, unsigned short seed, unsigned char layout)
{
    unsigned char types[GAME_TILES / 2];
    unsigned char index;
    if (layout == GAME_TURTLE)
        turtle_tiles(game);
    else
        pyramid_tiles(game);
    seed = deal_seed_state(seed);
    do {
        for (index = 0; index < GAME_FLOWERS; index++) {
            types[index * 2] = index;
            types[index * 2 + 1] = index;
        }
        for (index = 0; index < (GAME_FACES - GAME_FLOWERS) / 2; index++)
            types[GAME_FLOWERS * 2 + index] = GAME_FLOWERS + index * 2;
        for (index = GAME_TILES / 2 - 1; index; index--) {
            unsigned char other = deal_random(&seed, index + 1);
            unsigned char type = types[index];
            types[index] = types[other];
            types[other] = type;
        }
    } while (!deal_layout(game, types, &seed));
    /* deal_list is free once dealing is done: it keeps the solution for hints. */
    for (index = 0; index < GAME_TILES; index++)
        deal_list[index] = ((const unsigned char *)game->history)[index];
    game_restart(game);
}

unsigned char game_neighbor_start(const struct Game *game, unsigned char index)
{
    const struct GameTile *tile = &game->tiles[index];
    unsigned char first = index;
    while (first) {
        const struct GameTile *other = &game->tiles[first - 1];
        if (other->z != tile->z || other->y + GAME_PITCH_Y < tile->y)
            break;
        first--;
    }
    return first;
}

bool game_free(const struct Game *game, unsigned char index)
{
    const struct GameTile *tile;
    unsigned char i;
    bool left = false, right = false;
    if (index >= GAME_TILES || game->tiles[index].removed)
        return false;
    tile = &game->tiles[index];
    if (index) {
        const struct GameTile *other = &game->tiles[index - 1];
        left = !other->removed && other->z == tile->z && other->y == tile->y &&
               other->x + GAME_PITCH_X == tile->x;
    }
    if (index + 1 < GAME_TILES) {
        const struct GameTile *other = &game->tiles[index + 1];
        right = !other->removed && other->z == tile->z && other->y == tile->y &&
                tile->x + GAME_PITCH_X == other->x;
    }
    if (left && right)
        return false;
    for (i = game_neighbor_start(game, index); i < GAME_TILES; i++) {
        const struct GameTile *other = &game->tiles[i];
        if (other->z != tile->z || other->y > tile->y + GAME_PITCH_Y)
            break;
        if (other->removed ||
            other->y + GAME_PITCH_Y <= tile->y ||
            tile->y + GAME_PITCH_Y <= other->y)
            continue;
        if (other->x + GAME_PITCH_X == tile->x)
            left = true;
        if (tile->x + GAME_PITCH_X == other->x)
            right = true;
        if (left && right)
            return false;
    }
    i = GAME_TILES;
    while (i) {
        const struct GameTile *other = &game->tiles[--i];
        if (other->z <= tile->z)
            break;
        if (other->removed ||
            (unsigned)other->y + GAME_FACE_HEIGHT <= tile->y ||
            other->y >= (unsigned)tile->y + GAME_FACE_HEIGHT)
            continue;
        if (other->x < (unsigned)tile->x + GAME_FACE_WIDTH &&
            (unsigned)other->x + GAME_FACE_WIDTH > tile->x)
            return false;
    }
    return true;
}

static unsigned char match_type(unsigned char type)
{
    return type >= GAME_SEASONS ? GAME_FLOWERS + 1 :
           type >= GAME_FLOWERS ? GAME_FLOWERS : type;
}

bool game_match(unsigned char first, unsigned char second)
{
    return first < GAME_FACES && second < GAME_FACES &&
           match_type(first) == match_type(second);
}

bool game_remove(struct Game *game, unsigned char first, unsigned char second)
{
    if (first == second || !game_free(game, first) || !game_free(game, second) ||
        !game_match(game->tiles[first].type, game->tiles[second].type))
        return false;
    game->history[game->history_count].first = first;
    game->history[game->history_count].second = second;
    game->history_count++;
    game->tiles[first].removed = game->tiles[second].removed = true;
    game->remaining -= 2;
    return true;
}

bool game_undo(struct Game *game, unsigned char *first, unsigned char *second)
{
    if (!game->history_count)
        return false;
    game->history_count--;
    *first = game->history[game->history_count].first;
    *second = game->history[game->history_count].second;
    game->tiles[*first].removed = game->tiles[*second].removed = false;
    game->remaining += 2;
    return true;
}

unsigned char game_hit(const struct Game *game, unsigned x, unsigned char y)
{
    unsigned char i = GAME_TILES;
    while (i) {
        const struct GameTile *tile = &game->tiles[--i];
        if (!tile->removed && x >= tile->x && x < (unsigned)tile->x + GAME_DRAW_WIDTH &&
            y >= tile->y && y < (unsigned)tile->y + GAME_DRAW_HEIGHT)
            return i;
    }
    return GAME_NONE;
}

unsigned char game_next(const struct Game *game, unsigned char after)
{
    unsigned char i, index = after;
    for (i = 0; i < GAME_TILES; i++) {
        index = index >= GAME_TILES - 1 ? 0 : index + 1;
        if (game_free(game, index))
            return index;
    }
    return GAME_NONE;
}

bool game_find_pair(const struct Game *game, unsigned char *first, unsigned char *second)
{
    unsigned char i, seen[GAME_MATCH_TYPES];
    for (i = 0; i < GAME_MATCH_TYPES; i++)
        seen[i] = GAME_NONE;
    for (i = 0; i < GAME_TILES; i++)
        if (game_free(game, i)) {
            unsigned char type = match_type(game->tiles[i].type);
            if (seen[type] != GAME_NONE) {
                *first = seen[type];
                *second = i;
                return true;
            }
            seen[type] = i;
        }
    *first = *second = GAME_NONE;
    return false;
}

bool game_has_pair(const struct Game *game)
{
    unsigned char first, second;
    return game_find_pair(game, &first, &second);
}

/* The hint plan: pairs in removal order, in deal_state (free after dealing;
 * it has a spare pair, see plan_find). */
#define plan deal_state

/* Position of tile t in the plan. Always present after game_new; a board
 * edited by hand afterwards may break that: the spare pair then absorbs the
 * repair and the replay in game_hint rejects the plan. */
static unsigned char plan_find(unsigned char t)
{
    unsigned char i = 0;
    while (i < GAME_TILES && plan[i] != t)
        i++;
    return i;
}

/* The plan starts as the dealt solution, and each pair the player removed
 * repairs it: a plan pair just drops out; two tiles from different plan
 * pairs (the same match type, so the partners left behind match too) drop
 * out and the earlier pair's partner joins the later pair. The plan always
 * holds exactly the remaining tiles. Removed tiles only free others, so a
 * plan pair stays removable, but a joined pair can fail when one partner
 * blocks the other: replay the plan on the board, then undo the replay. */
bool game_hint(struct Game *game, unsigned char *first, unsigned char *second)
{
    const struct GamePair *move = game->history;
    unsigned char i, a, b, count = game->history_count;
    bool ok;
    for (i = 0; i < GAME_TILES; i++)
        plan[i] = deal_list[i];
    for (i = count; i; i--, move++) {
        a = plan_find(move->first);
        b = plan_find(move->second);
        if (a > b) {
            unsigned char t = a;
            a = b;
            b = t;
        }
        plan[b] = plan[a ^ 1];   /* a no-op when a and b are one pair */
        plan[a] = plan[a ^ 1] = GAME_NONE;
    }
    for (i = 0; i < GAME_TILES; i += 2)
        if (plan[i] != GAME_NONE && !game_remove(game, plan[i], plan[i + 1]))
            break;
    ok = !game->remaining;
    *first = *second = GAME_NONE;
    if (game->history_count != count) {
        *first = game->history[count].first;
        *second = game->history[count].second;
    }
    while (game->history_count != count)
        game_undo(game, &a, &b);
    return ok;
}
