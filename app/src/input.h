#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Единый слой действий DualShock 4 и навигации (чистый C11 без SDL/Orbis). */

typedef enum InputAction {
    ACT_NONE = 0,
    ACT_UP,
    ACT_DOWN,
    ACT_LEFT,
    ACT_RIGHT,
    ACT_CONFIRM,
    ACT_BACK,
    ACT_SQUARE,
    ACT_TRIANGLE,
    ACT_OPTIONS,
    ACT_L1,
    ACT_R1,
    ACT_L2,
    ACT_R2
} InputAction;

typedef enum PadGlyph {
    GLYPH_NONE = -1,
    GLYPH_CROSS = 0,
    GLYPH_CIRCLE,
    GLYPH_SQUARE,
    GLYPH_TRIANGLE,
    GLYPH_L1,
    GLYPH_R1,
    GLYPH_L2,
    GLYPH_R2,
    GLYPH_OPTIONS,
    GLYPH_DPAD,
    GLYPH_LR,
    GLYPH_UD,
    GLYPH_COUNT,     /* число конкретных предрендеренных иконок */
    GLYPH_CONFIRM,   /* логическая кнопка «OK» (зависит от раскладки) */
    GLYPH_BACK       /* логическая кнопка «Назад» (зависит от раскладки) */
} PadGlyph;

#define INPUT_DPAD_UP    1u
#define INPUT_DPAD_DOWN  2u
#define INPUT_DPAD_LEFT  4u
#define INPUT_DPAD_RIGHT 8u

#define INPUT_STICK_ENTER    14000
#define INPUT_STICK_RELEASE   9000
#define INPUT_REPEAT_INITIAL   360u
#define INPUT_REPEAT_STEP      110u

/* Системная раскладка консоли: true — ○ подтверждает (азиатский регион), false — ✕. */
void input_set_system_circle_ok(bool circle_ok);
bool input_system_circle_ok(void);

/* Режим confirm_mode: 0 — как в системе, 1 — ✕, 2 — ○. */
bool input_is_circle_confirm(int confirm_mode);
PadGlyph input_resolve_glyph(PadGlyph g, int confirm_mode);
const char *input_confirm_sym(int confirm_mode);
const char *input_back_sym(int confirm_mode);

/* Преобразует лицевую кнопку DS4 (0=Cross, 1=Circle, 2=Square, 3=Triangle) в действие. */
InputAction input_map_face(int raw_btn, int confirm_mode);

/* Определяет направление (0=UP, 1=DOWN, 2=LEFT, 3=RIGHT, -1=нейтрально) по D-pad и левому стику. */
int input_dir_from_pad(uint8_t dpad_mask, int16_t lx, int16_t ly, int prev_dir);

typedef struct {
    int dir;
    uint32_t next_ms;
} InputRepeat;

void input_repeat_reset(InputRepeat *r, int dir);
InputAction input_repeat_tick(InputRepeat *r, int dir, uint32_t now_ms);
