#include "input.h"
#include "survival.h"
#include <ogc/lwp_watchdog.h>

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

/* Trigger travel, of 255, at which a press starts and at which it ends; a resting trigger reads well under the second. */
#define TRIGGER_ON 80
#define TRIGGER_OFF 55
/* A held menu direction repeats after the first delay, then at the second interval, in milliseconds. */
#define REPEAT_DELAY_MS 350
#define REPEAT_EVERY_MS 100

int input_gamecube;

/* A GameCube trigger as a button that needs only a light press. Sets now and returns whether it just went down. */
static int light_trigger(int value, int clicked, int *now)
{
	int was = *now;
	*now = clicked || value >= (was ? TRIGGER_OFF : TRIGGER_ON);
	return *now && !was;
}

/* The directions to repeat this frame while one is held. */
static u32 repeat_directions(u32 dirs)
{
	static u32 last;
	static u64 due;
	if (dirs != last) {
		last = dirs;
		due = gettime() + millisecs_to_ticks(REPEAT_DELAY_MS);
		return 0;
	}
	if (!dirs || gettime() < due) return 0;
	due = gettime() + millisecs_to_ticks(REPEAT_EVERY_MS);
	return dirs;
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
	static int left_down, right_down;
	int left_hit, right_hit;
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
	in->pressed |= repeat_directions(dirs | (in->held & (IN_UP | IN_DOWN | IN_LEFT | IN_RIGHT)));
	left_hit = light_trigger(PAD_TriggerL(0), (PAD_ButtonsHeld(0) & PAD_TRIGGER_L) != 0, &left_down);
	right_hit = light_trigger(PAD_TriggerR(0), (PAD_ButtonsHeld(0) & PAD_TRIGGER_R) != 0, &right_down);
	if (left_down) in->held |= IN_PLACE;
	if (right_down) in->held |= IN_DESTROY;
	if (left_hit) in->pressed |= IN_PLACE | IN_TAB_PREV;
	if (right_hit) in->pressed |= IN_DESTROY | IN_TAB_NEXT;
	/* which controller was touched last, for the button hints */
	if (PAD_ButtonsHeld(0) || stick_x != 0.0f || stick_y != 0.0f || left_down || right_down) input_gamecube = 1;
	if (WPAD_ButtonsHeld(0)) input_gamecube = 0;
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
