#include "input.h"

static bool s_sys_circle_ok;

void input_set_system_circle_ok(bool circle_ok)
{
    s_sys_circle_ok = circle_ok;
}

bool input_system_circle_ok(void)
{
    return s_sys_circle_ok;
}

bool input_is_circle_confirm(int confirm_mode)
{
    if (confirm_mode == 1) return false;
    if (confirm_mode == 2) return true;
    return s_sys_circle_ok;
}

PadGlyph input_resolve_glyph(PadGlyph g, int confirm_mode)
{
    bool c = input_is_circle_confirm(confirm_mode);
    if (g == GLYPH_CONFIRM) return c ? GLYPH_CIRCLE : GLYPH_CROSS;
    if (g == GLYPH_BACK)    return c ? GLYPH_CROSS  : GLYPH_CIRCLE;
    return g;
}

const char *input_confirm_sym(int confirm_mode)
{
    return input_is_circle_confirm(confirm_mode) ? "○" : "✕";
}

const char *input_back_sym(int confirm_mode)
{
    return input_is_circle_confirm(confirm_mode) ? "✕" : "○";
}

InputAction input_map_face(int raw_btn, int confirm_mode)
{
    bool c = input_is_circle_confirm(confirm_mode);
    switch (raw_btn) {
    case 0:  return c ? ACT_BACK    : ACT_CONFIRM;
    case 1:  return c ? ACT_CONFIRM : ACT_BACK;
    case 2:  return ACT_SQUARE;
    case 3:  return ACT_TRIANGLE;
    default: return ACT_NONE;
    }
}

static int iabs_int(int v)
{
    return v < 0 ? -v : v;
}

int input_dir_from_pad(uint8_t dpad_mask, int16_t lx, int16_t ly, int prev_dir)
{
    if (dpad_mask) {
        if (dpad_mask & INPUT_DPAD_UP)    return 0;
        if (dpad_mask & INPUT_DPAD_DOWN)  return 1;
        if (dpad_mask & INPUT_DPAD_LEFT)  return 2;
        if (dpad_mask & INPUT_DPAD_RIGHT) return 3;
    }

    int ix = (int)lx;
    int iy = (int)ly;
    int ax = iabs_int(ix);
    int ay = iabs_int(iy);

    int tx = (prev_dir == 2 || prev_dir == 3) ? INPUT_STICK_RELEASE : INPUT_STICK_ENTER;
    int ty = (prev_dir == 0 || prev_dir == 1) ? INPUT_STICK_RELEASE : INPUT_STICK_ENTER;

    bool x_on = ax >= tx;
    bool y_on = ay >= ty;
    if (!x_on && !y_on) return -1;

    if (x_on && y_on) {
        /* Доминирующая ось предотвращает диагональный дребезг. */
        if (ax >= ay) return ix < 0 ? 2 : 3;
        return iy < 0 ? 0 : 1;
    }
    if (x_on) return ix < 0 ? 2 : 3;
    return iy < 0 ? 0 : 1;
}

static InputAction dir_to_action(int dir)
{
    switch (dir) {
    case 0:  return ACT_UP;
    case 1:  return ACT_DOWN;
    case 2:  return ACT_LEFT;
    case 3:  return ACT_RIGHT;
    default: return ACT_NONE;
    }
}

void input_repeat_reset(InputRepeat *r, int dir)
{
    if (!r) return;
    r->dir = dir;
    r->next_ms = 0;
}

InputAction input_repeat_tick(InputRepeat *r, int dir, uint32_t now_ms)
{
    if (!r) return ACT_NONE;
    if (dir < 0) {
        r->dir = -1;
        r->next_ms = 0;
        return ACT_NONE;
    }
    if (dir != r->dir) {
        r->dir = dir;
        r->next_ms = now_ms + INPUT_REPEAT_INITIAL;
        return dir_to_action(dir);
    }
    if ((int32_t)(now_ms - r->next_ms) >= 0) {
        r->next_ms = now_ms + INPUT_REPEAT_STEP;
        return dir_to_action(dir);
    }
    return ACT_NONE;
}
