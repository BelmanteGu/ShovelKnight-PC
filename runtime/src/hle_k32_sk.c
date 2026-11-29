/* kernel32 functions Shovel Knight imports beyond the Rayman Origins set: vectored exception handlers (registered,
 * never called), wide string helpers, global memory locks, 64-bit file seeks, process lists (empty) and device I/O
 * (not available, the game's SDL2 asked for it to read HID devices).
 * What it does not do: exceptions (a registered handler is not run: faults are reported by process.c).
 */
#include <string.h>

#include "hle.h"

#define K(name) uint32_t k32_##name(CPU *c, uint32_t a)

K(AddVectoredExceptionHandler) { (void)c; (void)a; return 0x00DEC0DEu; }   /* a non-NULL handle */
K(RemoveVectoredExceptionHandler) { (void)c; (void)a; return 1; }
K(SetPriorityClass) { (void)c; (void)a; return 1; }
K(OutputDebugStringW) { (void)c; char s[1024]; w2utf8(ARG(0), s, sizeof s); usf_log("debug: %s\n", s); return 0; }
K(lstrlenW) { (void)c; return ARG(0) ? (uint32_t)wlen(ARG(0)) : 0; }
K(lstrcatW) {
    (void)c;
    size_t n = wlen(ARG(0)), m = wlen(ARG(1));
    memmove(HOST(ARG(0) + 2u * (uint32_t)n), HOST(ARG(1)), 2 * (m + 1));
    return ARG(0);
}
K(LocalFree) { (void)c; if (ARG(0)) gfree(ARG(0)); return 0; }
K(GlobalLock) { (void)c; return ARG(0); }                              /* GlobalAlloc hands out fixed memory */
K(GlobalUnlock) { (void)c; (void)a; return 1; }
uint32_t k32_WaitForSingleObject(CPU *c, uint32_t a);
K(WaitForSingleObjectEx) { return k32_WaitForSingleObject(c, a); }    /* (handle, ms, alertable): no APCs here */
K(CompareStringA) {                                                    /* (lcid, flags, s1, n1, s2, n2) */
    (void)c;
    const char *s1 = STR(ARG(2)), *s2 = STR(ARG(4));
    size_t n1 = (int)ARG(3) < 0 ? strlen(s1) : ARG(3), n2 = (int)ARG(5) < 0 ? strlen(s2) : ARG(5);
    int r = (ARG(1) & 1) ? strncasecmp(s1, s2, n1 < n2 ? n1 : n2) : strncmp(s1, s2, n1 < n2 ? n1 : n2);
    if (!r) r = n1 < n2 ? -1 : n1 > n2;
    return r < 0 ? 1 : r > 0 ? 3 : 2;                                  /* CSTR_LESS_THAN / GREATER / EQUAL */
}
K(FormatMessageW) { (void)a; set_last_error(c, 317); return 0; }      /* ERROR_MR_MID_NOT_FOUND */
uint32_t k32_SetFilePointer(CPU *c, uint32_t a);
K(SetFilePointerEx) {                                                  /* (file, LARGE_INTEGER dist, LARGE_INTEGER *new, method) */
    uint32_t hi = gmalloc(4);
    W32(hi, ARG(2));
    uint32_t args = gmalloc(16);                                       /* SetFilePointer(file, lo, &hi, method) */
    W32(args, ARG(0)); W32(args + 4, ARG(1)); W32(args + 8, hi); W32(args + 12, ARG(4));
    uint32_t lo = k32_SetFilePointer(c, args);
    uint32_t ok = !(lo == 0xFFFFFFFFu && R32(teb_of(c) + 0x34u));
    if (ok && ARG(3)) { W32(ARG(3), lo); W32(ARG(3) + 4, R32(hi)); }
    gfree(args);
    gfree(hi);
    return ok;
}
K(Process32First) { (void)a; set_last_error(c, 18); return 0; }     /* ERROR_NO_MORE_FILES */
K(Process32Next) { (void)a; set_last_error(c, 18); return 0; }
K(DeviceIoControl) { (void)a; set_last_error(c, 1); return 0; }      /* ERROR_INVALID_FUNCTION */
K(CancelIo) { (void)c; (void)a; return 1; }
K(GetOverlappedResult) { (void)a; set_last_error(c, 1); return 0; }
