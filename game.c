#include "game.h"

static unsigned char deal_random(unsigned short *seed, unsigned char limit)
{
    *seed = (unsigned short)(*seed * 25173u + 13849u);
    return (*seed >> 8) % limit;
}

void game_restart(struct Game *game)
{
    unsigned char i;
    for (i = 0; i < GAME_TILES; i++)
        game->tiles[i].removed = false;
    game->remaining = GAME_TILES;
    game->history_count = 0;
}

void game_new(struct Game *game, unsigned short seed)
{
    static const unsigned char widths[] = {12, 8, 4, 2};
    static const unsigned char heights[] = {8, 4, 3, 2};
    static const unsigned char left[] = {32, 74, 116, 138};
    static const unsigned char top[] = {38, 70, 76, 80};
    static const unsigned char starts[] = {0, 96, 128, 140};
    unsigned char types[GAME_TILES / 2], first[8], last[8], ends[16];
    unsigned char z, x, y, index = 0;
    for (z = 0; z < 4; z++)
        for (y = 0; y < heights[z]; y++)
            for (x = 0; x < widths[z]; x++) {
                struct GameTile *tile = &game->tiles[index++];
                tile->x = left[z] + x * 18;
                tile->y = top[z] + y * 18;
                tile->z = z;
            }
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

    /* Pair free row ends on the highest remaining layer, then work down.
     * Each layer has even size, so there are always at least two free ends. */
    index = 0;
    z = 4;
    while (z) {
        unsigned char pairs;
        z--;
        for (y = 0; y < heights[z]; y++) {
            first[y] = starts[z] + y * widths[z];
            last[y] = first[y] + widths[z] - 1;
        }
        pairs = widths[z] * heights[z] / 2;
        while (pairs--) {
            unsigned char count = 0, pick, a, b;
            for (y = 0; y < heights[z]; y++)
                if (first[y] <= last[y]) {
                    ends[count++] = first[y];
                    if (first[y] != last[y])
                        ends[count++] = last[y];
                }
            pick = deal_random(&seed, count);
            a = ends[pick];
            ends[pick] = ends[--count];
            b = ends[deal_random(&seed, count)];
            game->tiles[a].type = types[index++];
            game->tiles[b].type = game->tiles[a].type +
                                 (game->tiles[a].type >= GAME_FLOWERS ? 1 : 0);
            y = (a - starts[z]) / widths[z];
            if (a == first[y])
                first[y]++;
            else
                last[y]--;
            y = (b - starts[z]) / widths[z];
            if (b == first[y])
                first[y]++;
            else
                last[y]--;
        }
    }
    game_restart(game);
}

bool game_free(const struct Game *game, unsigned char index)
{
    const struct GameTile *tile;
    unsigned char i;
    bool left = false, right = false;
    if (index >= GAME_TILES || game->tiles[index].removed)
        return false;
    tile = &game->tiles[index];
    if (index > 0) {
        const struct GameTile *other = &game->tiles[index - 1];
        left = !other->removed && other->z == tile->z && other->y == tile->y &&
               (unsigned)other->x + 18 == tile->x;
    }
    if (index + 1 < GAME_TILES) {
        const struct GameTile *other = &game->tiles[index + 1];
        right = !other->removed && other->z == tile->z && other->y == tile->y &&
                other->x == (unsigned)tile->x + 18;
    }
    if (left && right)
        return false;
    i = GAME_TILES;
    while (i) {
        const struct GameTile *other = &game->tiles[--i];
        if (other->z <= tile->z)
            break;
        if (other->removed ||
            (unsigned)other->y + 16 <= tile->y || other->y >= (unsigned)tile->y + 16)
            continue;
        if (other->x < (unsigned)tile->x + 16 &&
            (unsigned)other->x + 16 > tile->x)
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
        if (!tile->removed && x >= tile->x && x < (unsigned)tile->x + 16 &&
            y >= tile->y && y < (unsigned)tile->y + 18)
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
