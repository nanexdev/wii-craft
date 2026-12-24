#include "input.h"
#include "items.h"
#include "menu.h"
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

/* C-stick travel at which the view turns at full speed */
#define LOOK_STICK_RANGE 56.0f
/* frames until a held Wii Remote direction turns the view at full speed */
#define LOOK_RAMP_FRAMES 18.0f
/* how long after a screen closes a press of the sneak button is still taken for the closing one, in milliseconds */
#define SNEAK_QUIET_MS 250
/* how long Start is held in a screen to throw the stack out, in milliseconds */
#define DROP_HOLD_MS 400

int input_gamecube;

static int in_play(void)
{
	return ui_screen == UI_GAME && !inventory_open;
}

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

/* In play the GameCube d-pad steps along the hotbar, left and right, and up changes the view. In a screen it moves the cursor like any other direction.
 * Returns the pad buttons that are used up this way. */
static u32 dpad_in_play(u32 *pressed)
{
	static u32 last;
	static u64 due;
	const u32 down = PAD_ButtonsDown(0), sideways = PAD_ButtonsHeld(0) & (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT);
	u32 step = down & (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT);
	if (!in_play()) {
		last = 0;
		return 0;
	}
	if (sideways != last) {
		last = sideways;
		due = gettime() + millisecs_to_ticks(REPEAT_DELAY_MS);
	} else if (sideways && gettime() >= due) {
		due = gettime() + millisecs_to_ticks(REPEAT_EVERY_MS);
		step |= sideways;
	}
	if (step & PAD_BUTTON_LEFT) *pressed |= IN_CYCLE_BACK;
	else if (step) *pressed |= IN_CYCLE;
	if (down & PAD_BUTTON_UP) *pressed |= IN_VIEW;
	return PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT | PAD_BUTTON_UP | PAD_BUTTON_DOWN;
}

/* In a screen of the world Start held throws the stack out: the triggers and then the C-stick did it, and both were pushed by accident.
 * A tap still pauses, once it is let go. Returns the pad buttons that are used up this way. */
static u32 start_in_screen(u32 *pressed)
{
	static u64 since; /* when Start went down in this screen, 0 when there is nothing to wait for */
	if (ui_screen != UI_GAME || !inventory_open) {
		since = 0;
		return 0;
	}
	if (PAD_ButtonsDown(0) & PAD_BUTTON_START) since = gettime();
	if (since && !(PAD_ButtonsHeld(0) & PAD_BUTTON_START)) {
		*pressed |= IN_PAUSE;
		since = 0;
	} else if (since && gettime() - since >= millisecs_to_ticks(DROP_HOLD_MS)) {
		*pressed |= IN_DROP;
		since = 0;
	}
	return PAD_BUTTON_START;
}

/* The C-stick as a look rate: it reaches less far than the main stick, starts from nothing at the edge of its dead zone, and is gentler near the middle, for aiming. */
static f32 look_axis(s8 value)
{
	f32 v = (f32)value / LOOK_STICK_RANGE, tilt = (fabsf(v) - STICK_DEAD) / (1.0f - STICK_DEAD);
	if (tilt <= 0.0f) return 0.0f;
	if (tilt > 1.0f) tilt = 1.0f;
	tilt *= 0.45f + 0.55f * tilt;
	return v < 0.0f ? -tilt : tilt;
}

/* What was held when a screen closed belongs to the screen: the B that shut the inventory does not sneak, nor the A jump, until it is let go and pressed again.
 * A second B right after counts as closing too. */
static void forget_screen_buttons(InputState *in)
{
	static u32 stale;
	static int was_playing;
	static u64 quiet_until;
	const int playing = in_play();
	if (playing && !was_playing) {
		stale = ~0u;
		quiet_until = gettime() + millisecs_to_ticks(SNEAK_QUIET_MS);
	}
	was_playing = playing;
	if (!playing) return;
	if ((in->pressed & IN_CLIMB_DOWN) && gettime() < quiet_until) {
		in->pressed &= ~IN_CLIMB_DOWN;
		stale |= IN_CLIMB_DOWN;
	}
	stale &= in->held & ~in->pressed;
	in->held &= ~stale;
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
	u32 dirs, taken, cycle = 0, look;
	static f32 look_time;
	f32 look_step;
	memset(in, 0, sizeof(*in));
	taken = dpad_in_play(&cycle);
	taken |= start_in_screen(&cycle);
	in->pressed = cycle | map_buttons(WPAD_ButtonsDown(0), wpad_map, wpad_count) | map_buttons(PAD_ButtonsDown(0) & ~taken, pad_map, pad_count);
	in->held = map_buttons(WPAD_ButtonsHeld(0), wpad_map, wpad_count) | map_buttons(PAD_ButtonsHeld(0) & ~taken, pad_map, pad_count);
	/* in play B sneaks; in a screen it only goes back */
	if (in_play()) {
		if (PAD_ButtonsDown(0) & PAD_BUTTON_B) in->pressed |= IN_CLIMB_DOWN;
		if (PAD_ButtonsHeld(0) & PAD_BUTTON_B) in->held |= IN_CLIMB_DOWN;
	}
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
	/* only the Wii Remote's d-pad turns the view: the GameCube pad has the C-stick for that */
	look = map_buttons(WPAD_ButtonsHeld(0), wpad_map, wpad_count);
	look_time = look & (IN_LEFT | IN_RIGHT | IN_UP | IN_DOWN) ? fminf(look_time + 1.0f, LOOK_RAMP_FRAMES) : 0.0f;
	look_step = 0.35f + 0.65f * look_time / LOOK_RAMP_FRAMES;
	if (look & IN_LEFT) in->yaw_rate += look_step;
	if (look & IN_RIGHT) in->yaw_rate -= look_step;
	if (look & IN_UP) in->pitch_rate += look_step;
	if (look & IN_DOWN) in->pitch_rate -= look_step;
	look_x = look_axis(PAD_SubStickX(0));
	look_y = look_axis(PAD_SubStickY(0));
	in->yaw_rate = clamp_unit(in->yaw_rate - look_x);
	in->pitch_rate = clamp_unit(in->pitch_rate + look_y);
	in->forward = clamp_unit(in->forward);
	in->strafe = clamp_unit(in->strafe);
	forget_screen_buttons(in);
}
