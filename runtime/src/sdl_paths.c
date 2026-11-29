/* SDL_GetBasePath and SDL_GetPrefPath answered natively, as the Windows paths the game expects.
 *
 * What it does: the base path is the game folder as the game sees it (C:\ShovelKnight\), the pref path is the
 * per-user folder under AppData\Roaming that SDL2 would make; both are created on the host side by the file layer
 * (hle_k32_file.c maps C:\ to the game folder or to our data folder). The strings are guest heap memory: the game
 * frees them with SDL_free.
 * What it does not do: anything with psapi.dll, which SDL2's Windows code loads for the executable's path.
 */
#include <string.h>
#include <sys/stat.h>

#include "game.h"
#include "hle.h"

#define N(name) uint32_t n_SDL_##name(CPU *c, uint32_t a)

static uint32_t guest_dup(const char *s) {
    uint32_t g = gmalloc((uint32_t)strlen(s) + 1);
    memcpy(HOST(g), s, strlen(s) + 1);
    return g;
}

N(GetBasePath) { (void)c; (void)a; return guest_dup(GAME_WIN_DIR "\\"); }
N(GetPrefPath) {                                                /* (org, app) */
    (void)c;
    char win[600], host[1200];
    const char *org = ARG(0) ? STR(ARG(0)) : "", *app = ARG(1) ? STR(ARG(1)) : "";
    if (org[0]) snprintf(win, sizeof win, "C:\\Users\\player\\AppData\\Roaming\\%s\\%s\\", org, app);
    else snprintf(win, sizeof win, "C:\\Users\\player\\AppData\\Roaming\\%s\\", app);
    host_path(win, host, sizeof host);
    for (char *p = host + 1; *p; p++)                           /* mkdir -p */
        if (*p == '/') { *p = 0; mkdir(host, 0755); *p = '/'; }
    mkdir(host, 0755);
    usf_log("SDL_GetPrefPath -> %s (%s)\n", win, host);
    return guest_dup(win);
}
