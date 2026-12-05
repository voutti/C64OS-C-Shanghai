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

static void pyramid_tiles(struct Game *game)
{
    static const unsigned char widths[] = {12, 8, 4, 2};
    static const unsigned char heights[] = {8, 4, 3, 2};
    static const unsigned char left[] = {44, 88, 132, 155};
    static const unsigned char top[] = {48, 78, 84, 87};
    unsigned char z, x, y, index = 0;
    for (z = 0; z < 4; z++)
        for (y = 0; y < heights[z]; y++)
            for (x = 0; x < widths[z]; x++) {
                struct GameTile *tile = &game->tiles[index++];
                tile->x = left[z] + x * GAME_PITCH_X;
                tile->y = top[z] + y * GAME_PITCH_Y;
                tile->z = z;
            }
}

static void turtle_tiles(struct Game *game)
{
    static const unsigned char widths[] = {12, 8, 10, 12, 12, 10, 8, 12};
    unsigned char row, col, z, index = 0;
    for (row = 0; row < 8; row++) {
        unsigned left = 35 + ((12 - widths[row]) / 2) * GAME_PITCH_X;
        if (row == 4) {
            game->tiles[index++] = (struct GameTile){16, 107, 0, 0, false};
            game->tiles[index++] = (struct GameTile){263, 107, 0, 0, false};
            game->tiles[index++] = (struct GameTile){282, 107, 0, 0, false};
        }
        for (col = 0; col < widths[row]; col++)
            game->tiles[index++] = (struct GameTile){
                left + col * GAME_PITCH_X, 48 + row * GAME_PITCH_Y, 0, 0, false};
    }
    for (z = 1; z <= 3; z++) {
        unsigned char width = 8 - z * 2;
        for (row = 0; row < width; row++)
            for (col = 0; col < width; col++)
                game->tiles[index++] = (struct GameTile){
                    73 + z * (GAME_PITCH_X + 3) + col * GAME_PITCH_X,
                    48 + z * (GAME_PITCH_Y - 7) + row * GAME_PITCH_Y, z, 0, false};
    }
    game->tiles[index] = (struct GameTile){151, 84, 4, 0, false};
}

static void deal_pair(struct Game *game, unsigned char first, unsigned char second,
                      unsigned char type)
{
    game->tiles[first].type = type;
    game->tiles[second].type = type + (type >= GAME_FLOWERS ? 1 : 0);
}

static unsigned char deal_rows(struct Game *game, const unsigned char *types,
                                unsigned char *first, unsigned char *last,
                                unsigned char rows, unsigned short *seed)
{
    unsigned char ends[16], row, tiles = 0, pair = 0;
    for (row = 0; row < rows; row++)
        tiles += last[row] - first[row] + 1;
    while (pair < tiles / 2) {
        unsigned char count = 0, pick, a, b;
        for (row = 0; row < rows; row++)
            if (first[row] <= last[row]) {
                ends[count++] = first[row];
                if (first[row] != last[row])
                    ends[count++] = last[row];
            }
        pick = deal_random(seed, count);
        a = ends[pick];
        ends[pick] = ends[--count];
        b = ends[deal_random(seed, count)];
        deal_pair(game, a, b, types[pair++]);
        for (row = 0; row < rows; row++) {
            if (a == first[row])
                first[row]++;
            else if (a == last[row])
                last[row]--;
            if (b == first[row])
                first[row]++;
            else if (b == last[row])
                last[row]--;
        }
    }
    return pair;
}

static void turtle_deal(struct Game *game, const unsigned char *types, unsigned short *seed)
{
    static const unsigned char first[] = {139, 141, 123, 127, 131, 135,
                                          87, 93, 99, 105, 111, 117,
                                          1, 12, 20, 30, 45, 57, 67, 75};
    static const unsigned char last[] = {140, 142, 126, 130, 134, 138,
                                         92, 98, 104, 110, 116, 122,
                                         10, 19, 29, 41, 56, 66, 74, 86};
    static const unsigned char starts[] = {0, 2, 6, 12};
    static const unsigned char rows[] = {2, 4, 6, 8};
    unsigned char a[8], b[8], layer, row, pair = 0;
    /* Pair the single cap with the left ear before peeling the even layers.
     * The right ears are cleared outside-in before peeling the base rows. */
    deal_pair(game, 143, 42, types[pair++]);
    for (layer = 0; layer < 4; layer++) {
        if (layer == 3) {
            deal_pair(game, 44, 0, types[pair++]);
            deal_pair(game, 43, 11, types[pair++]);
        }
        for (row = 0; row < rows[layer]; row++) {
            a[row] = first[starts[layer] + row];
            b[row] = last[starts[layer] + row];
        }
        pair += deal_rows(game, types + pair, a, b, rows[layer], seed);
    }
}

void game_new(struct Game *game, unsigned short seed, unsigned char layout)
{
    static const unsigned char widths[] = {12, 8, 4, 2};
    static const unsigned char heights[] = {8, 4, 3, 2};
    static const unsigned char starts[] = {0, 96, 128, 140};
    unsigned char types[GAME_TILES / 2], first[8], last[8];
    unsigned char index, z, y;
    if (layout == GAME_TURTLE)
        turtle_tiles(game);
    else
        pyramid_tiles(game);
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
    if (layout == GAME_TURTLE) {
        turtle_deal(game, types, &seed);
        game_restart(game);
        return;
    }

    /* Pair free row ends on the highest remaining layer, then work down.
     * Each layer has even size, so there are always at least two free ends. */
    index = 0;
    z = 4;
    while (z) {
        z--;
        for (y = 0; y < heights[z]; y++) {
            first[y] = starts[z] + y * widths[z];
            last[y] = first[y] + widths[z] - 1;
        }
        index += deal_rows(game, types + index, first, last, heights[z], &seed);
    }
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
