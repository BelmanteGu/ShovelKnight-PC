/* Test tools for finding bugs without playing to them: jump to a game state, and (later) cheats.
 *
 * What it does: SK_STATE=<index> asks the game, once the title screen is up, to go to that game state, through the
 * game's own request (0x404390 on the state manager 0xD34070: index, transition out, transition in; the title
 * screen calls it with 289). The indices are the state table's (0xCB0988, 28 bytes each; see
 * private/analysis/gamestates.txt): 13 the Plains (Black Knight at its end), 116 the level map, 205 the Black Knight
 * boss challenge. Called from the swap, on the game's thread.
 * SK_PAD=<from>-<to>:<button>[,...]: holds a button of the virtual gamepad (touch.c; on PC it needs SK_TOUCH=1) from
 * frame <from> to frame <to> (SDL gamepad buttons: 0 A/jump, 2 X/attack, 6 start, 11 up, 12 down, 13 left, 14 right).
 * SK_CHEAT=1: the player takes no damage and anything the player hits dies at once. The life of every creature is a
 * component whose virtual method 0x73BD40 (thiscall, 2 arguments: flags, the hit) takes a hit off its life (+0x20,
 * a float) and handles the death; its one vtable slot (0xBF31BC) is pointed at a thunk here. The player is the object
 * at [0xD072CC], its life component at +0xBD0 (found with SK_FINDHP): its hits are dropped; any other component's
 * life is set near zero first, so the game's own code applies the hit and runs the death (the boss's included).
 * A build with -DSK_CHEAT_BUILD (tools/android/build_native.sh with SK_CFLAGS) has the cheat on by default: the test
 * APK, never the one released.
 * What it does not do: anything without its variable set.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "hle.h"

#define STATE_MGR 0x00D34070u
#define GAMESTATE_MENU_TITLE 289

void touch_set_button(int button, int down);

static void scripted_pad(uint32_t frame) {
    const char *spec = getenv("SK_PAD");
    for (const char *p = spec; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL) {
        unsigned a = 0, b = 0;
        int btn = 0;
        if (sscanf(p, "%u-%u:%d", &a, &b, &btn) != 3) continue;
        if (frame == a) touch_set_button(btn, 1);
        if (frame == b) touch_set_button(btn, 0);
    }
}

/* SK_FINDHP=<frame>: research. At that frame every heap float equal to 8.0 (the player's full life) is noted; the
 * first that later reads 7.0 (one hit) is reported and a write watch is put on it (process.c), which names the
 * lifted function that writes it at the next hit. */
static void find_hp(uint32_t frame) {
    static uint32_t *cand, ncand, found;
    const char *e = getenv("SK_FINDHP");
    if (!e || found) return;
    uint32_t heap_top(void), top = heap_top();
    if (frame == (uint32_t)atoi(e)) {
        cand = malloc(sizeof *cand * 65536);
        for (uint32_t a = 0x11100000u; a + 4 <= top && ncand < 65536; a += 4) if (R32(a) == 0x41000000u) cand[ncand++] = a;
        fprintf(stderr, "usf: findhp: %u floats of 8.0\n", ncand);
        return;
    }
    for (uint32_t i = 0; cand && i < ncand; i++)
        if (R32(cand[i]) == 0x40E00000u) {
            found = cand[i];
            extern uint32_t usf_watch_page, usf_watch_addr;
            usf_watch_page = found & ~0xFFFu;
            usf_watch_addr = found;
            mprotect(HOST(usf_watch_page), 4096, PROT_READ);
            fprintf(stderr, "usf: findhp: frame %u, %08x is 7.0: watching it\n", frame, found);
            for (uint32_t a = 0x00C8A000u; a < 0x00D3A000u; a += 4) {      /* globals pointing near it (its owner) */
                uint32_t v = R32(a);
                if (v <= found && found - v < 0x2000) fprintf(stderr, "usf: findhp: [%08x] = %08x (+%x)\n", a, v, found - v);
                if (v >= 0x11100000u && v < top - 0x100) {           /* one level down */
                    for (uint32_t k = 0; k < 0x100; k += 4) {
                        uint32_t w = R32(v + k);
                        if (w <= found && found - w < 0x2000)
                            fprintf(stderr, "usf: findhp: [[%08x]+%x] = %08x (+%x)\n", a, k, w, found - w);
                    }
                }
            }
            return;
        }
}

#define TAKE_HIT 0x0073BD40u
#define TAKE_HIT_SLOT 0x00BF31BCu
#define PLAYER_PTR 0x00D072CCu
static uint32_t cheat_hit(CPU *c, uint32_t a) {
    uint32_t comp = c->ecx, player = R32(PLAYER_PTR);
    if (player && comp == player + 0xBD0u && (R32(a) & 1)) return c->eax;   /* the player: no damage */
    if ((R32(a) & 1) && R32(comp + 0x20) != 0) {
        float tiny = 0.01f;
        uint32_t bits;
        memcpy(&bits, &tiny, 4);
        W32(comp + 0x20, bits);                                 /* anyone else: one hit is enough */
    }
    return guest_thiscall(c, comp, TAKE_HIT, 2, R32(a), R32(a + 4));
}
static void cheat_install(void) {
    static int done;
    const char *e = getenv("SK_CHEAT");
#ifdef SK_CHEAT_BUILD                                          /* the test APK: on unless SK_CHEAT=0 */
    if (!e) e = "1";
#endif
    if (done || !e || e[0] != '1') return;
    done = 1;
    if (R32(TAKE_HIT_SLOT) != TAKE_HIT) { fprintf(stderr, "usf: cheat: vtable slot not found\n"); return; }
    W32(TAKE_HIT_SLOT, usf_thunk_fn("cheat!take_hit", cheat_hit, 2, CONV_STDCALL));
    fprintf(stderr, "usf: cheat on: no damage to the player, one-hit kills\n");
}

void devtools_frame(CPU *c, uint32_t frame);
void devtools_frame(CPU *c, uint32_t frame) {
    cheat_install();
    scripted_pad(frame);
    find_hp(frame);
    static int jumped, title_frames;
    const char *st = getenv("SK_STATE");
    if (st && !jumped) {
        if (R32(STATE_MGR + 0xC) == GAMESTATE_MENU_TITLE) title_frames++;
        if (title_frames > 60) {                               /* the title settled: ask for the state */
            jumped = 1;
            uint32_t idx = (uint32_t)atoi(st);
            fprintf(stderr, "usf: devtools: frame %u, state %u -> %u\n", frame, R32(STATE_MGR + 0xC), idx);
            guest_thiscall(c, STATE_MGR, 0x00404390u, 3, idx, 0u, 0u);
        }
    }
}
