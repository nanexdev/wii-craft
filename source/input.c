#include "input.h"
#include "survival.h"

static f32 clamp_unit(f32 v)
{
	if (v > 1.0f) return 1.0f;
	if (v < -1.0f) return -1.0f;
	return v;
}

static f32 stick_axis(s8 value)
{
	f32 v = (f32)value / STICK_RANGE;
	if (fabsf(v) < STICK_DEAD) return 0.0f;
	return clamp_unit(v);
}

static u32 map_buttons(u32 buttons, const ButtonMap *map, int count)
{
	u32 actions = 0;
	int i;
	for (i = 0; i < count; ++i)
		if (buttons & map[i].button) actions |= map[i].action;
	return actions;
}

/* Reads both controllers into one action set; a Wii Remote and a GameCube pad can be used together. */
void read_input(InputState *in)
{
	static u32 stick_dirs_prev;
	const WPADData *wd = WPAD_Data(0);
	const int wpad_count = sizeof(wpad_map) / sizeof(wpad_map[0]);
	const int pad_count = sizeof(pad_map) / sizeof(pad_map[0]);
	f32 stick_x, stick_y, look_x, look_y;
	u32 dirs;
	memset(in, 0, sizeof(*in));
	in->pressed = map_buttons(WPAD_ButtonsDown(0), wpad_map, wpad_count) | map_buttons(PAD_ButtonsDown(0), pad_map, pad_count);
	in->held = map_buttons(WPAD_ButtonsHeld(0), wpad_map, wpad_count) | map_buttons(PAD_ButtonsHeld(0), pad_map, pad_count);
	if (wd->exp.type == WPAD_EXP_NUNCHUK) {
		const struct joystick_t *stick = &wd->exp.nunchuk.js;
		if (stick->mag > 0.18f) {
			f32 angle = stick->ang * PI / 180.0f;
			f32 magnitude = (stick->mag - 0.18f) / 0.82f;
			in->forward += cosf(angle) * magnitude;
			in->strafe += -sinf(angle) * magnitude;
		}
	}
	stick_x = stick_axis(PAD_StickX(0));
	stick_y = stick_axis(PAD_StickY(0));
	in->forward += stick_y;
	in->strafe -= stick_x;
	/* Left stick presses also count as menu directions, edge-triggered. */
	dirs = (stick_y > 0.5f ? IN_UP : 0) | (stick_y < -0.5f ? IN_DOWN : 0) | (stick_x < -0.5f ? IN_LEFT : 0) | (stick_x > 0.5f ? IN_RIGHT : 0);
	in->pressed |= dirs & ~stick_dirs_prev;
	stick_dirs_prev = dirs;
	if (in->held & IN_LEFT) in->yaw_rate += 1.0f;
	if (in->held & IN_RIGHT) in->yaw_rate -= 1.0f;
	if (in->held & IN_UP) in->pitch_rate += 1.0f;
	if (in->held & IN_DOWN) in->pitch_rate -= 1.0f;
	look_x = stick_axis(PAD_SubStickX(0));
	look_y = stick_axis(PAD_SubStickY(0));
	in->yaw_rate = clamp_unit(in->yaw_rate - look_x);
	in->pitch_rate = clamp_unit(in->pitch_rate + look_y);
	in->forward = clamp_unit(in->forward);
	in->strafe = clamp_unit(in->strafe);
}
