#pragma once
#include "common.h"

/* EntityMinecart of 1.7.10 and its five kinds that have a use here: plain, chest, furnace, TNT and hopper. */
#define CART_MAX 24
enum { CART_RIDE, CART_CHEST, CART_FURNACE, CART_TNT, CART_HOPPER };

/* One cart as saved. */
typedef struct {
	f32 x, y, z, vx, vz, push_x, push_z, yaw;
	s32 fuel;
	s16 fuse;
	u8 kind, spare;
	ItemStack slots[27]; /* of a chest or hopper cart */
} CartRecord;

int carts_load_textures(void);
void carts_reset(void);
void carts_update(f32 forward, f32 ticks);
void carts_draw(void);
int carts_place(int item); /* on the targeted rail; 1 when the press was used */
int carts_in_view(void);
void carts_attack_view(void);
int carts_use_view(void); /* rides, opens or fuels the cart under the crosshair */
int carts_riding(void);
void carts_dismount(void);
void carts_leave(void);
int carts_on(int x, int y, int z); /* whether a cart is in the cell */
int carts_add_chest(f32 x, f32 y, f32 z, int shape, const ItemStack slots[27]);
int carts_room(void);
int carts_reading(int x, int y, int z); /* the comparator's reading of a container cart there */
int carts_pack(CartRecord *out);
void carts_unpack(const CartRecord *in, int count);
