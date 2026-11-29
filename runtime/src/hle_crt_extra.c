/* msvcr100.dll: the few functions Shovel Knight imports that the Rayman Origins (msvcr90) set did not have.
 *
 * What it does: toupper, vsprintf, _strrev, 64-bit file positions, _copysign, ldexp (double results on the x87 stack)
 * and system (refused: the game has no reason to start programs).
 * What it does not do: _CIasin (with the other _CI helpers in hle_crt_rt.c).
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "hle_crt.h"
#include "usf/x87.h"

#define D(name) uint32_t x_##name(CPU *c, uint32_t a)

D(toupper) { (void)c; return ARG(0) < 256 ? (uint32_t)toupper((int)ARG(0)) : ARG(0); }
D(vsprintf) {                                                  /* (dst, fmt, va): x_sprintf with a va_list */
    (void)c;
    char tmp[65536];
    size_t n = crt_format(tmp, sizeof tmp, STR(ARG(1)), ARG(2), 0);
    if (n >= sizeof tmp) n = sizeof tmp - 1;
    memcpy(HOST(ARG(0)), tmp, n + 1);
    return (uint32_t)n;
}
D(_strrev) {
    (void)c;
    char *s = (char *)HOST(ARG(0));
    for (size_t i = 0, j = strlen(s); i + 1 < j; i++, j--) { char t = s[i]; s[i] = s[j - 1]; s[j - 1] = t; }
    return ARG(0);
}
uint32_t x_fseek(CPU *c, uint32_t a);
uint32_t x_ftell(CPU *c, uint32_t a);
D(_fseeki64) {                                                 /* (FILE *, __int64 offset, origin): files under 2 GiB */
    uint32_t args = a;
    int64_t off = (int64_t)((uint64_t)ARG(2) << 32 | ARG(1));
    /* reuse fseek: rewrite the arguments as (FILE *, long, origin) on a scratch copy of the frame */
    uint32_t save1 = ARG(1), save2 = ARG(2);
    W32(args + 4, (uint32_t)(int32_t)off);
    W32(args + 8, ARG(3));
    uint32_t r = x_fseek(c, args);
    W32(args + 4, save1);
    W32(args + 8, save2);
    return r;
}
D(_ftelli64) {
    uint32_t r = x_ftell(c, a);
    return ret64(c, r == 0xFFFFFFFFu ? 0xFFFFFFFFFFFFFFFFull : (uint64_t)r);
}
D(_copysign) { FPUSH(copysign(RF64(a), RF64(a + 8))); return 0; }
D(ldexp) { FPUSH(ldexp(RF64(a), (int)ARG(2))); return 0; }
D(system) { (void)c; usf_log("system(\"%s\") refused\n", ARG(0) ? STR(ARG(0)) : ""); return 0xFFFFFFFFu; }

/* the CRT's _fmode and _commode variables (imported as data): a dword each, 0 (text mode, no commit) */
static uint32_t data_dword(uint32_t *slot) { if (!*slot) *slot = gcalloc(4); return *slot; }
uint32_t d_fmode(CPU *c, uint32_t a) { (void)c; (void)a; static uint32_t g; return data_dword(&g); }
uint32_t d_commode(CPU *c, uint32_t a) { (void)c; (void)a; static uint32_t g; return data_dword(&g); }
