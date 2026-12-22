#pragma once
#include "common.h"

/* Where the player appears, by the rules of 1.7.10. */
void choose_spawn(void); /* the world spawn point, from the seed alone */
void spawn_at_world(const char *loading_text); /* a new player: scattered about the world spawn */
void respawn_player(void); /* after death: beside the bed, or as a new player */
void spawn_settle(void); /* lifts the player out of anything that grew over them in the first moments */
