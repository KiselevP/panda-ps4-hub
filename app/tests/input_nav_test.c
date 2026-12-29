#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "input.h"

int main(void)
{
    /* 1. Системная и ручная раскладка ✕ / ○ */
    input_set_system_circle_ok(false);
    assert(!input_system_circle_ok());
    assert(!input_is_circle_confirm(0));
    assert(!input_is_circle_confirm(1));
    assert(input_is_circle_confirm(2));
    assert(input_map_face(0, 0) == ACT_CONFIRM);
    assert(input_map_face(1, 0) == ACT_BACK);
    assert(input_map_face(2, 0) == ACT_SQUARE);
    assert(input_map_face(3, 0) == ACT_TRIANGLE);
    assert(input_resolve_glyph(GLYPH_CONFIRM, 0) == GLYPH_CROSS);
    assert(input_resolve_glyph(GLYPH_BACK, 0) == GLYPH_CIRCLE);
    assert(strcmp(input_confirm_sym(0), "✕") == 0);
    assert(strcmp(input_back_sym(0), "○") == 0);

    input_set_system_circle_ok(true);
    assert(input_system_circle_ok());
    assert(input_is_circle_confirm(0));
    assert(!input_is_circle_confirm(1));
    assert(input_is_circle_confirm(2));
    assert(input_map_face(0, 0) == ACT_BACK);
    assert(input_map_face(1, 0) == ACT_CONFIRM);
    assert(input_map_face(0, 1) == ACT_CONFIRM);
    assert(input_map_face(1, 1) == ACT_BACK);
    assert(input_resolve_glyph(GLYPH_CONFIRM, 0) == GLYPH_CIRCLE);
    assert(input_resolve_glyph(GLYPH_BACK, 0) == GLYPH_CROSS);
    assert(strcmp(input_confirm_sym(0), "○") == 0);
    assert(strcmp(input_back_sym(0), "✕") == 0);

    /* 2. D-pad приоритетнее левого стика */
    assert(input_dir_from_pad(INPUT_DPAD_UP, 30000, 0, -1) == 0);
    assert(input_dir_from_pad(INPUT_DPAD_DOWN, -30000, 0, -1) == 1);
    assert(input_dir_from_pad(INPUT_DPAD_LEFT, 0, 30000, -1) == 2);
    assert(input_dir_from_pad(INPUT_DPAD_RIGHT, 0, -30000, -1) == 3);

    /* 3. Мёртвая зона и гистерезис левого стика */
    assert(input_dir_from_pad(0, 0, 0, -1) == -1);
    assert(input_dir_from_pad(0, 13999, 0, -1) == -1);
    assert(input_dir_from_pad(0, 14000, 0, -1) == 3);
    assert(input_dir_from_pad(0, 9500, 0, 3) == 3);      /* удержание выше порога отпускания */
    assert(input_dir_from_pad(0, 8999, 0, 3) == -1);     /* отпущено ниже порога */
    assert(input_dir_from_pad(0, -14000, 0, -1) == 2);
    assert(input_dir_from_pad(0, -32768, 0, -1) == 2);   /* проверка граничного int16_t */
    assert(input_dir_from_pad(0, 0, -14000, -1) == 0);
    assert(input_dir_from_pad(0, 0, -32768, -1) == 0);
    assert(input_dir_from_pad(0, 0, 14000, -1) == 1);
    assert(input_dir_from_pad(0, 0, 9000, 1) == 1);
    assert(input_dir_from_pad(0, 0, 8999, 1) == -1);

    /* 4. Доминирующая ось при диагонали */
    assert(input_dir_from_pad(0, 20000, 15000, -1) == 3);
    assert(input_dir_from_pad(0, 15000, 20000, -1) == 1);
    assert(input_dir_from_pad(0, -16000, -25000, -1) == 0);
    assert(input_dir_from_pad(0, -25000, -16000, -1) == 2);

    /* 5. Автоповтор направлений */
    InputRepeat r;
    input_repeat_reset(&r, -1);
    assert(input_repeat_tick(&r, -1, 1000) == ACT_NONE);
    assert(input_repeat_tick(&r, 3, 1000) == ACT_RIGHT);       /* мгновенный первый шаг */
    assert(input_repeat_tick(&r, 3, 1200) == ACT_NONE);        /* ждём initial=360 */
    assert(input_repeat_tick(&r, 3, 1359) == ACT_NONE);
    assert(input_repeat_tick(&r, 3, 1360) == ACT_RIGHT);       /* первый автоповтор */
    assert(input_repeat_tick(&r, 3, 1469) == ACT_NONE);        /* ждём step=110 */
    assert(input_repeat_tick(&r, 3, 1470) == ACT_RIGHT);       /* второй автоповтор */
    assert(input_repeat_tick(&r, 1, 1480) == ACT_DOWN);        /* смена направления сразу */
    assert(input_repeat_tick(&r, -1, 1500) == ACT_NONE);       /* отпускание */
    assert(input_repeat_tick(&r, 1, 1510) == ACT_DOWN);        /* повторное нажатие сразу */

    puts("input_nav ok");
    return 0;
}
