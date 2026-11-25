#ifndef SHANGHAI_GAME_H
#define SHANGHAI_GAME_H

#include <stdbool.h>

#define GAME_TILES 144
#define GAME_NONE 255

struct GameTile {
    unsigned char x, y, z, type;
    bool removed;
};

struct GamePair {
    unsigned char first, second;
};

struct Game {
    /* Layer, row, column order: bottom-to-top, then top-to-bottom/left-to-right. */
    struct GameTile tiles[GAME_TILES];
    unsigned char remaining;
    struct GamePair history[GAME_TILES / 2];
    unsigned char history_count;
};

void game_new(struct Game *game, unsigned short seed);
void game_restart(struct Game *game);
bool game_free(const struct Game *game, unsigned char index);
bool game_remove(struct Game *game, unsigned char first, unsigned char second);
bool game_undo(struct Game *game, unsigned char *first, unsigned char *second);
bool game_find_pair(const struct Game *game, unsigned char *first, unsigned char *second);
unsigned char game_hit(const struct Game *game, unsigned x, unsigned char y);
unsigned char game_next(const struct Game *game, unsigned char after);
bool game_has_pair(const struct Game *game);

#endif
