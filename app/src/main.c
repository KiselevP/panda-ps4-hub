#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <wchar.h>
#include <orbis/ImeDialog.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>

#include <SDL.h>
#include <orbis/libkernel.h>
#include <orbis/SystemService.h>
#include <orbis/Sysmodule.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>

#include "app.h"
#include "input.h"
#include "screens.h"
#include "ui/ui.h"
#include "net/net.h"
#include "sys/log.h"
#include "sys/fs.h"
#include "sys/config.h"
#include "sys/wishlist.h"
#include "sys/update.h"
#include "catalog/genres.h"
#include "files.h"
#include "sys/fw.h"
#include "sys/crash.h"
#include "net/server.h"
#include "dl.h"
#include "install/install.h"

App g_app;

void app_status(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_app.status, sizeof g_app.status, fmt, ap);
    va_end(ap);
    g_app.status_until = SDL_GetTicks() + 4000;
    g_app.status_is_error = false;
}

void app_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_app.status, sizeof g_app.status, fmt, ap);
    va_end(ap);
    g_app.status_until = SDL_GetTicks() + 10000;   /* в ошибке совет, что делать, — его надо успеть прочитать */
    g_app.status_is_error = true;
}

static SDL_Joystick *pad;

static bool btn(int b)
{
    static uint32_t prev;
    if (!pad) return false;
    uint8_t now = SDL_JoystickGetButton(pad, b);
    uint8_t was = (prev >> b) & 1;
    if (now && !was) log_printf("pad button %d", b);
    if (now) prev |= 1u << b;
    else prev &= ~(1u << b);
    return now && !was;
}

/* OpenOrbis SDL2 PS4_JoystickUpdate.ds4_map (подтверждено по .rodata libSDL2.a):
   0=Cross, 1=Circle, 2=Square, 3=Triangle, 4=L1, 5=R1, 9=OPTIONS (0x0008), 18=L2, 19=R2. */
#define PAD_BTN_OPTIONS 9

/* В OpenOrbis SDL2 PS4_JoystickUpdate пропускает SDL_PrivateJoystickAxis при возврате стика
   в [-1000..+1000], поэтому ось залипает после отпускания. Читаем левый стик напрямую
   через уже открытый SDL2 дескриптор scePadGetHandle + scePadReadState (без scePadOpen). */
static void read_left_stick(int16_t *lx, int16_t *ly)
{
    static int32_t s_pad_handle = -1;
    static bool s_handle_tried = false;
    if (!s_handle_tried && pad) {
        s_handle_tried = true;
        int32_t uid = -1;
        sceUserServiceInitialize(NULL);
        if (sceUserServiceGetInitialUser(&uid) == 0 && uid >= 0) {
            s_pad_handle = scePadGetHandle(uid, ORBIS_PAD_PORT_TYPE_STANDARD, 0);
        }
        if (s_pad_handle < 0 && sceUserServiceGetForegroundUser(&uid) == 0 && uid >= 0) {
            s_pad_handle = scePadGetHandle(uid, ORBIS_PAD_PORT_TYPE_STANDARD, 0);
        }
        log_printf("pad direct handle=%d (uid=%d)", (int)s_pad_handle, (int)uid);
    }
    if (s_pad_handle >= 0) {
        OrbisPadData pd;
        memset(&pd, 0, sizeof pd);
        if (scePadReadState(s_pad_handle, &pd) == 0) {
            *lx = (int16_t)(((int)pd.leftStick.x - 128) * 256);
            *ly = (int16_t)(((int)pd.leftStick.y - 128) * 256);
            return;
        }
    }
    *lx = (pad && SDL_JoystickNumAxes(pad) >= 2) ? SDL_JoystickGetAxis(pad, 0) : 0;
    *ly = (pad && SDL_JoystickNumAxes(pad) >= 2) ? SDL_JoystickGetAxis(pad, 1) : 0;
}

#ifndef ORBIS_SYSTEM_SERVICE_PARAM_ID_ENTER_BUTTON_ASSIGN
#define ORBIS_SYSTEM_SERVICE_PARAM_ID_ENTER_BUTTON_ASSIGN 1000
#endif

static uint8_t dpad_mask(void)
{
    if (!pad) return 0;
    int h = SDL_JoystickGetHat(pad, 0);
    uint8_t m = 0;
    if (h & SDL_HAT_UP)    m |= INPUT_DPAD_UP;
    if (h & SDL_HAT_DOWN)  m |= INPUT_DPAD_DOWN;
    if (h & SDL_HAT_LEFT)  m |= INPUT_DPAD_LEFT;
    if (h & SDL_HAT_RIGHT) m |= INPUT_DPAD_RIGHT;
    return m;
}

static void refresh_free(void)
{
    g_app.free_bytes = fs_free_bytes(HUB_ROOT);
}

static void open_screen(Screen s)
{
    if (g_app.job) return;
    g_app.screen = s;
    g_app.sidebar_focus = false;
    g_app.sidebar_sel = ui_nav_index(s);
    if (s != SCREEN_ITEM) { g_app.sel = 0; g_app.scroll = 0; }
    if (s == SCREEN_CATALOG && !g_app.cat) screens_start_catalog(1);
    if (s == SCREEN_SETTINGS) { refresh_free(); screens_settings_refresh(); }
    if (s == SCREEN_LIBRARY) screens_start_library();
    if (s == SCREEN_FILES) files_open();
    if (s == SCREEN_SEARCH && !g_app.search) g_app.sel = 0;
}

static InputAction map_sdl_key(int key)
{
    switch (key) {
    case SDLK_UP:           return ACT_UP;
    case SDLK_DOWN:         return ACT_DOWN;
    case SDLK_LEFT:         return ACT_LEFT;
    case SDLK_RIGHT:        return ACT_RIGHT;
    case SDLK_RETURN:       return ACT_CONFIRM;
    case SDLK_ESCAPE:       return ACT_BACK;
    case SDLK_s:            return ACT_SQUARE;
    case SDLK_t:            return ACT_TRIANGLE;
    case SDLK_o:
    case SDLK_m:
    case SDLK_TAB:          return ACT_OPTIONS;
    case SDLK_LSHIFT:
    case SDLK_LEFTBRACKET:  return ACT_L1;
    case SDLK_RSHIFT:
    case SDLK_RIGHTBRACKET: return ACT_R1;
    case SDLK_PAGEUP:       return ACT_L2;
    case SDLK_PAGEDOWN:     return ACT_R2;
    default:                return ACT_NONE;
    }
}

static void on_action(InputAction act)
{
    if (act == ACT_NONE || g_app.ime_open) return;

    if (g_app.sidebar_focus) {
        int nav_n = ui_nav_count();
        Screen cur = g_app.screen == SCREEN_ITEM ? g_app.item_from : g_app.screen;
        if (act == ACT_UP) {
            if (g_app.sidebar_sel > 0) g_app.sidebar_sel--;
        } else if (act == ACT_DOWN) {
            if (g_app.sidebar_sel + 1 < nav_n) g_app.sidebar_sel++;
        } else if (act == ACT_CONFIRM || act == ACT_RIGHT) {
            Screen target = ui_nav_screen(g_app.sidebar_sel);
            if (target == g_app.screen) {
                g_app.sidebar_focus = false;
            } else {
                open_screen(target);
            }
        } else if (act == ACT_BACK) {
            g_app.sidebar_focus = false;
            g_app.sidebar_sel = ui_nav_index(cur);
        } else if (act == ACT_TRIANGLE) {
            open_screen(SCREEN_SEARCH);
            screens_open_search_ime();
        }
        return;
    }

    bool handled = (g_app.screen == SCREEN_FILES) ? files_action(act) : screens_action(act);
    if (!handled && (act == ACT_LEFT || act == ACT_BACK)) {
        Screen cur = g_app.screen == SCREEN_ITEM ? g_app.item_from : g_app.screen;
        g_app.sidebar_focus = true;
        g_app.sidebar_sel = ui_nav_index(cur);
    }
}

/* musl внутри eboot: libc.threads_minus_1 (смещение 0xc в struct __libc). Потоки создаёт pthread
   системы, musl о них не знает и держит malloc/free без блокировок — отсюда порча кучи и вылеты
   при одновременной работе потоков загрузки. Взводим счётчик до первого потока. */
extern char __libc[];
static volatile int *const musl_threads_minus_1 = (volatile int *)(__libc + 0xc);

int main(int argc, char *argv[])
{
    *musl_threads_minus_1 = 1;
    setvbuf(stdout, NULL, _IONBF, 0);

    memset(&g_app, 0, sizeof g_app);
    g_app.screen = SCREEN_CATALOG;

    srand((unsigned)time(NULL) ^ (unsigned)SDL_GetTicks());   /* peer_id/DHT id не должны совпадать между запусками */
    fs_init();
    log_open();
    log_printf("musl threads_minus_1=%d (блокировки malloc включены)", *musl_threads_minus_1);
    cfg_load();
    wishlist_load();
    genres_load();
    crash_init();
    log_printf("jpgdec=%d pngdec=%d",
               sceSysmoduleLoadModule(ORBIS_SYSMODULE_JPEG_DEC),
               sceSysmoduleLoadModule(ORBIS_SYSMODULE_PNG_DEC));
    fw_detect();
    {
        int32_t enter_assign = 1; /* по умолчанию ✕ (западная раскладка) */
        int rc = sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_ENTER_BUTTON_ASSIGN, &enter_assign);
        if (rc == 0) input_set_system_circle_ok(enter_assign == 0);
        log_printf("enter_button_assign=%d (rc=0x%x) circle_ok=%d", (int)enter_assign, (unsigned)rc, input_system_circle_ok() ? 1 : 0);
    }
    net_init();
    srv_start();

    log_printf("SDL_Init(0)");
    sceKernelUsleep(200000);
    int sdl_rc = SDL_Init(0);
    log_printf("SDL_Init=%d (%s)", sdl_rc, SDL_GetError());
    log_printf("SDL_VideoInit");
    sdl_rc = SDL_VideoInit(NULL);
    log_printf("SDL_VideoInit=%d (%s)", sdl_rc, SDL_GetError());
    log_printf("SDL_InitSubSystem(JOYSTICK)");
    sdl_rc = SDL_InitSubSystem(SDL_INIT_JOYSTICK);
    log_printf("joystick=%d (%s)", sdl_rc, SDL_GetError());

    SDL_ShowCursor(SDL_DISABLE);

    log_printf("CreateWindow");
    SDL_Window *win = SDL_CreateWindow(APP_TITLE, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       1920, 1080, 0);
    if (!win) { log_printf("window: %s", SDL_GetError()); for (;;) sceKernelSleep(1); }

    log_printf("GetWindowSurface");
    SDL_Surface *fb = SDL_GetWindowSurface(win);
    if (!fb) { log_printf("GetWindowSurface failed"); for (;;) sceKernelSleep(1); }
    log_printf("winformat %s", SDL_GetPixelFormatName(SDL_GetWindowPixelFormat(win)));
    log_printf("surface %dx%d bpp %d fmt %s masks R%x G%x B%x A%x", fb ? fb->w : 0, fb ? fb->h : 0,
               fb ? fb->format->BytesPerPixel : 0, fb ? SDL_GetPixelFormatName(fb->format->format) : "?",
               fb ? fb->format->Rmask : 0, fb ? fb->format->Gmask : 0, fb ? fb->format->Bmask : 0,
               fb ? fb->format->Amask : 0);
    g_app.fb = fb;
    g_app.W = fb->w;
    g_app.H = fb->h;

    log_printf("ui_init");
    if (!ui_init(fb)) { log_printf("fonts failed"); }
    log_printf("ui ok");

    refresh_free();

    if (SDL_NumJoysticks() > 0) {
        pad = SDL_JoystickOpen(0);
        log_printf("joystick: %s", pad ? SDL_JoystickNameForIndex(0) : "open failed");
    }

    log_printf("start catalog");
    screens_start_catalog(1);
    screens_start_library();   /* метки «Установлено» в каталоге */
    dl_restore();
    log_printf("loop");

    InputRepeat rep;
    input_repeat_reset(&rep, -1);
    int frame = 0;
    upd_check(true);

    while (!g_app.quit) {
        const char *um = upd_poll();
        if (um) { if (upd_state() == UPD_ERROR) app_error("%s", um); else app_status("%s", um); }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) g_app.quit = true;
            else if (ev.type == SDL_KEYDOWN) { log_printf("sdl keydown %d", (int)ev.key.keysym.sym); on_action(map_sdl_key(ev.key.keysym.sym)); }
        }

        screens_poll_jobs();
        screens_settings_poll();
        files_poll();
        dl_poll();

        uint32_t now = SDL_GetTicks();
        /* Пока открыта системная клавиатура и полсекунды после неё геймпад наш не трогаем:
           иначе то же нажатие ✕, что выбрало букву или закрыло клавиатуру, откроет её снова. */
        static uint32_t ime_guard;
        if (g_app.ime_open) ime_guard = now + 500;
        bool pad_blocked = now < ime_guard;
        /* диагностика «фантомных» нажатий: каждое изменение кнопок, крестовины и стиков в лог */
        if (pad && g_cfg.debug) {
            static uint32_t raw_prev;
            static int hat_raw_prev, ax_prev[6];
            uint32_t raw = 0;
            int nb = SDL_JoystickNumButtons(pad);
            for (int b = 0; b < nb && b < 32; b++) if (SDL_JoystickGetButton(pad, b)) raw |= 1u << b;
            int hr = SDL_JoystickGetHat(pad, 0);
            if (raw != raw_prev || hr != hat_raw_prev) log_printf("pad raw buttons=0x%x hat=%d", raw, hr);
            raw_prev = raw; hat_raw_prev = hr;
            for (int a = 0; a < 6 && a < SDL_JoystickNumAxes(pad); a++) {
                int v = SDL_JoystickGetAxis(pad, a);
                if (abs(v - ax_prev[a]) > 12000) { log_printf("pad axis %d = %d", a, v); ax_prev[a] = v; }
            }
        }
        uint8_t dm = dpad_mask();
        int16_t lx = 0, ly = 0;
        read_left_stick(&lx, &ly);
        int d = input_dir_from_pad(dm, lx, ly, rep.dir);
        if (pad_blocked) {
            for (int b = 0; b < 24; b++) btn(b);   /* только обновляем «предыдущее» состояние кнопок */
            input_repeat_reset(&rep, d);           /* зажатое во время клавиатуры не должно сработать */
        } else {
            InputAction da = input_repeat_tick(&rep, d, now);
            if (da != ACT_NONE) on_action(da);
        }
        int sk = srv_take_key();
        if (sk) log_printf("key %d screen %d sel %d sidebar=%d", sk, g_app.screen, g_app.sel, g_app.sidebar_focus ? 1 : 0);
        switch (sk) {
        case 1: on_action(ACT_UP); break;
        case 2: on_action(ACT_DOWN); break;
        case 3: on_action(ACT_CONFIRM); break;
        case 4: if (g_app.ime_open) sceImeDialogAbort(); else on_action(ACT_BACK); break;   /* отладка: клавиатуру PS4 с Mac иначе не закрыть */
        case 5: on_action(ACT_TRIANGLE); break;
        case 10: on_action(ACT_SQUARE); break;
        case 11: on_action(ACT_L2); break;
        case 12: on_action(ACT_R2); break;
        case 13: on_action(ACT_OPTIONS); break;
        case 6: on_action(ACT_LEFT); break;
        case 7: on_action(ACT_RIGHT); break;
        case 8: on_action(ACT_L1); break;
        case 9: on_action(ACT_R1); break;
        default: break;
        }

        char sq[96];
        if (srv_take_search(sq, sizeof sq)) { g_app.sidebar_focus = false; screens_search(sq); }

        if (srv_take_shot()) {
            char p[64];
            snprintf(p, sizeof p, "/data/ps4hub/shot_%d.bmp", (int)SDL_GetTicks());
            log_printf("shot %s %d", p, ui_save_bmp(p));
        }

        if (pad_blocked) goto pad_done;
        if (btn(0)) on_action(input_map_face(0, g_cfg.confirm_btn));
        if (btn(1)) on_action(input_map_face(1, g_cfg.confirm_btn));
        if (btn(2)) on_action(ACT_SQUARE);
        if (btn(3)) on_action(ACT_TRIANGLE);
        if (btn(4)) on_action(ACT_L1);
        if (btn(5)) on_action(ACT_R1);
        if (btn(PAD_BTN_OPTIONS)) on_action(ACT_OPTIONS);
        if (btn(18)) on_action(ACT_L2);     /* L2 (OpenOrbis SDL2 ds4_map[18] = ORBIS_PAD_BUTTON_L2) */
        if (btn(19)) on_action(ACT_R2);     /* R2 (OpenOrbis SDL2 ds4_map[19] = ORBIS_PAD_BUTTON_R2) */
pad_done:;

        uint32_t t0 = SDL_GetTicks();
        ui_draw();
        uint32_t t1 = SDL_GetTicks();
        SDL_UpdateWindowSurface(win);
        if (g_cfg.debug && frame % 30 == 0) log_printf("frame %d draw=%u update=%u", frame, t1 - t0, SDL_GetTicks() - t1);
        frame++;
        if (g_cfg.debug && (frame < 120 || frame % 300 == 0)) log_printf("alive %d", frame);
        if (frame % 600 == 0) refresh_free();   /* место меняется по ходу загрузок */

        sceKernelUsleep(16000);
    }

    SDL_Quit();
    sceSystemServiceLoadExec("exit", NULL);
    return 0;
}
