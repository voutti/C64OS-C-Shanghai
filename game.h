#ifndef SHANGHAI_GAME_H
#define SHANGHAI_GAME_H

#include <stdbool.h>

#define GAME_TILES 144
#define GAME_FACE_WIDTH 20
#define GAME_FACE_HEIGHT 18
#define GAME_PITCH_X (GAME_FACE_WIDTH - 1)
#define GAME_PITCH_Y (GAME_FACE_HEIGHT - 1)
#define GAME_DRAW_WIDTH (GAME_FACE_WIDTH + 2)
#define GAME_DRAW_HEIGHT (GAME_FACE_HEIGHT + 2)
#define GAME_NONE 255
#define GAME_DOTS 0
#define GAME_BAMBOO 9
#define GAME_CHARACTERS 18
#define GAME_EAST 27
#define GAME_SOUTH 28
#define GAME_WEST 29
#define GAME_NORTH 30
#define GAME_RED 31
#define GAME_GREEN 32
#define GAME_WHITE 33
#define GAME_FLOWERS 34
#define GAME_SEASONS 38
#define GAME_FACES 42
#define GAME_MATCH_TYPES 36
#define GAME_TURTLE 0
#define GAME_PYRAMID 1

struct GameTile {
    unsigned short x;
    unsigned char y, z, type;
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

/* Deal a solvable board. Its removal order (a solution) is left in
 * game->history; history_count is 0. It is also kept for game_hint. */
void game_new(struct Game *game, unsigned short seed, unsigned char layout);
/* A pair that keeps the board solvable: the next pair of the dealt solution,
 * repaired for the pairs removed so far. False when the repaired solution
 * no longer works (undo to get back on it). True with GAME_NONE when the
 * board is empty. Needs the game most recently passed to game_new. */
bool game_hint(struct Game *game, unsigned char *first, unsigned char *second);
void game_restart(struct Game *game);
bool game_free(const struct Game *game, unsigned char index);
/* Requires a valid index; removed tiles retain their sorted coordinates. */
unsigned char game_neighbor_start(const struct Game *game, unsigned char index);
bool game_match(unsigned char first, unsigned char second);
bool game_remove(struct Game *game, unsigned char first, unsigned char second);
bool game_undo(struct Game *game, unsigned char *first, unsigned char *second);
bool game_find_pair(const struct Game *game, unsigned char *first, unsigned char *second);
unsigned char game_hit(const struct Game *game, unsigned x, unsigned char y);
unsigned char game_next(const struct Game *game, unsigned char after);
bool game_has_pair(const struct Game *game);

#endif
