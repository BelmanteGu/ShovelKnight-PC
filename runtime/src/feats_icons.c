/* The feats' icons, cut from the player's own copy into PNG files for Station-Z (which shows them on the phone only).
 *
 * What it does: reads the four icon sheets (menus/featsIcons.anb, ...King, ...Plague, ...Specter) out of
 * <game>/data/global_vram.pak and writes <dir>/icones/<id>.png for each feat, from a low-priority thread, skipping the
 * files already there. The formats, as found in the files (docs/PROGRESS.md, "Feat icons"):
 *  - .pak: u32 0, u32 count, u64 name-table offset at 0x10, u64 file offsets from 0x18; the name table is u64 offsets
 *    of C strings.
 *  - .anb (Yacht Club's animation file): after the animation records comes the marker ff ff ff 00, a u32 byte count
 *    and that many bytes of u32 name hashes (lookup3 hashlittle of the animation's name, seed 123456789, the hash the
 *    game uses for its keys). The animation record holding a hash has its frame index 0x18 bytes after it. Frame
 *    records are (u32 width, u32 height, u32 32, u32 0, u64 offset); the offset + 0x28 is the frame's pixels, RGBA,
 *    compressed with wfLZ. The frames are numbered in the order of their records.
 *  - wfLZ: "WFLZ", u32 packed size, u32 unpacked size, then blocks (u16 distance, u8 length, u8 literal count): a
 *    match of length + 4 bytes copied from distance back (when length is not 0), then the literals.
 * The PNG files are written without zlib (stored deflate blocks); an icon is at most 44x44, about 8 KB.
 * What it does not do: anything with the game running (it reads the files only), or the JSON (feats.c).
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>

#include "hle.h"

/* ---- lookup3 hashlittle (Bob Jenkins, public domain), little-endian reads ---- */
#define ROT(x, k) (((x) << (k)) | ((x) >> (32 - (k))))
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t hashlittle(const char *key, uint32_t init) {
    size_t n = strlen(key);
    const uint8_t *k = (const uint8_t *)key;
    uint32_t a, b, c;
    a = b = c = 0xdeadbeefu + (uint32_t)n + init;
    while (n > 12) {
        a += rd32(k); b += rd32(k + 4); c += rd32(k + 8);
        a -= c; a ^= ROT(c, 4);  c += b;  b -= a; b ^= ROT(a, 6);  a += c;  c -= b; c ^= ROT(b, 8);  b += a;
        a -= c; a ^= ROT(c, 16); c += b;  b -= a; b ^= ROT(a, 19); a += c;  c -= b; c ^= ROT(b, 4);  b += a;
        n -= 12; k += 12;
    }
    if (!n) return c;
    uint8_t t[12] = {0};
    memcpy(t, k, n);
    a += rd32(t); b += rd32(t + 4); c += rd32(t + 8);
    c ^= b; c -= ROT(b, 14); a ^= c; a -= ROT(c, 11); b ^= a; b -= ROT(a, 25);
    c ^= b; c -= ROT(b, 16); a ^= c; a -= ROT(c, 4);  b ^= a; b -= ROT(a, 14);
    c ^= b; c -= ROT(b, 24);
    return c;
}

/* ---- wfLZ ---- */
static uint8_t *wflz(const uint8_t *src, size_t avail, uint32_t *out_len) {
    if (avail < 12 || memcmp(src, "WFLZ", 4)) return NULL;
    uint32_t usz = rd32(src + 8), o = 0;
    size_t p = 12;
    uint8_t *out = malloc(usz ? usz : 1);
    if (!out) return NULL;
    while (o < usz) {
        if (p + 4 > avail) { free(out); return NULL; }
        uint32_t dist = (uint32_t)src[p] | (uint32_t)src[p + 1] << 8, len = src[p + 2], lit = src[p + 3];
        p += 4;
        if (len) {
            len += 4;
            if (dist == 0 || dist > o || o + len > usz) { free(out); return NULL; }
            for (uint32_t i = 0; i < len; i++, o++) out[o] = out[o - dist];
        }
        if (p + lit > avail || o + lit > usz) { free(out); return NULL; }
        memcpy(out + o, src + p, lit);
        o += lit; p += lit;
    }
    *out_len = usz;
    return out;
}

/* ---- PNG, stored deflate ---- */
static uint32_t crc_table[256];
static uint32_t crc(uint32_t c, const uint8_t *p, size_t n) {
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            crc_table[i] = v;
        }
    c = ~c;
    while (n--) c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n) {
    uint8_t h[8];
    be32(h, n);
    memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    if (n) fwrite(d, 1, n, f);
    uint32_t c = crc(crc(0, (const uint8_t *)type, 4), d, n);
    be32(h, c);
    fwrite(h, 1, 4, f);
}
static int write_png(const char *path, uint32_t w, uint32_t h, const uint8_t *rgba) {
    size_t raw_n = (size_t)h * (1 + 4 * w), nblk = raw_n / 65535 + 1;
    uint8_t *raw = malloc(raw_n), *z = malloc(raw_n + nblk * 5 + 6);
    if (!raw || !z) { free(raw); free(z); return -1; }
    for (uint32_t y = 0; y < h; y++) { raw[y * (1 + 4 * w)] = 0; memcpy(raw + y * (1 + 4 * w) + 1, rgba + (size_t)y * 4 * w, 4 * w); }
    size_t zn = 0;
    z[zn++] = 0x78; z[zn++] = 0x01;
    for (size_t o = 0; o < raw_n || o == 0;) {
        size_t n = raw_n - o > 65535 ? 65535 : raw_n - o;
        z[zn++] = o + n >= raw_n ? 1 : 0;
        z[zn++] = (uint8_t)n; z[zn++] = (uint8_t)(n >> 8); z[zn++] = (uint8_t)~n; z[zn++] = (uint8_t)(~n >> 8);
        memcpy(z + zn, raw + o, n);
        zn += n; o += n;
        if (!n) break;
    }
    uint32_t s1 = 1, s2 = 0;                                    /* adler32 */
    for (size_t i = 0; i < raw_n; i++) { s1 = (s1 + raw[i]) % 65521; s2 = (s2 + s1) % 65521; }
    be32(z + zn, s2 << 16 | s1);
    zn += 4;
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    int ok = -1;
    if (f) {
        static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
        uint8_t ihdr[13];
        be32(ihdr, w); be32(ihdr + 4, h);
        ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = ihdr[11] = ihdr[12] = 0;
        fwrite(sig, 1, 8, f);
        chunk(f, "IHDR", ihdr, 13);
        chunk(f, "IDAT", z, (uint32_t)zn);
        chunk(f, "IEND", NULL, 0);
        ok = fclose(f) == 0 && rename(tmp, path) == 0 ? 0 : -1;
    }
    free(raw); free(z);
    return ok;
}

/* ---- the .pak ---- */
static uint8_t *pak_file(FILE *f, const char *want, size_t *len) {
    uint8_t h[24];
    if (fseek(f, 0, SEEK_SET) || fread(h, 1, 24, f) != 24) return NULL;
    uint32_t cnt = rd32(h + 4);
    uint64_t nt;
    memcpy(&nt, h + 16, 8);
    uint64_t *offs = malloc(8 * (size_t)cnt), *noff = malloc(8 * (size_t)cnt);
    uint8_t *data = NULL;
    if (!offs || !noff) goto done;
    if (fseek(f, 0x18, SEEK_SET) || fread(offs, 8, cnt, f) != cnt) goto done;
    if (fseek(f, (long)nt, SEEK_SET) || fread(noff, 8, cnt, f) != cnt) goto done;
    for (uint32_t i = 0; i < cnt; i++) {
        char name[128] = {0};
        if (fseek(f, (long)noff[i], SEEK_SET) || !fread(name, 1, sizeof name - 1, f)) continue;
        if (strcmp(name, want)) continue;
        uint64_t end = nt;                                      /* the next file's start (offsets are not sorted) */
        for (uint32_t j = 0; j < cnt; j++) if (offs[j] > offs[i] && offs[j] < end) end = offs[j];
        *len = (size_t)(end - offs[i]);
        data = malloc(*len);
        if (data && (fseek(f, (long)offs[i], SEEK_SET) || fread(data, 1, *len, f) != *len)) { free(data); data = NULL; }
        break;
    }
done:
    free(offs); free(noff);
    return data;
}

/* one animation's first frame, as RGBA */
static uint8_t *anb_icon(const uint8_t *b, size_t n, const char *anim, uint32_t *w, uint32_t *h) {
    uint32_t want = hashlittle(anim, 123456789u), frame = UINT32_MAX;
    size_t mark = 0;                                            /* the marker whose hash list holds the name */
    for (size_t i = 0; i + 8 <= n && !mark; i += 4) {
        if (rd32(b + i) != 0x00FFFFFFu) continue;
        uint32_t cnt = rd32(b + i + 4) / 4;
        for (uint32_t k = 0; k < cnt && i + 8 + 4 * (size_t)k + 4 <= n; k++) if (rd32(b + i + 8 + 4 * k) == want) { mark = i; break; }
    }
    if (!mark) return NULL;
    for (size_t i = 0; i + 0x1c <= mark; i += 4) if (rd32(b + i) == want) { frame = rd32(b + i + 0x18); break; }
    uint32_t k = 0;
    for (size_t i = 0; i + 24 <= mark; i += 4) {                /* frame records, in order */
        uint32_t fw = rd32(b + i), fh = rd32(b + i + 4);
        uint64_t off;
        memcpy(&off, b + i + 16, 8);
        if (rd32(b + i + 8) != 32 || rd32(b + i + 12) || !fw || !fh || fw > 512 || fh > 512 || off + 0x28 + 12 > n ||
            memcmp(b + off + 0x28, "WFLZ", 4)) continue;
        if (k++ != frame) continue;
        uint32_t len = 0;
        uint8_t *px = wflz(b + off + 0x28, n - (size_t)off - 0x28, &len);
        if (px && len != fw * fh * 4) { free(px); px = NULL; }
        *w = fw; *h = fh;
        return px;
    }
    return NULL;
}

typedef struct { char dir[1100]; int n; char (*id)[80]; char (*sheet)[64]; char (*anim)[64]; volatile int *done; } Job;

static void *run(void *arg) {
    Job *j = arg;
    setpriority(PRIO_PROCESS, 0, 19);
    char p[1300];
    snprintf(p, sizeof p, "%s/icones", j->dir);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/data/global_vram.pak", g_game_dir);
    FILE *f = fopen(p, "rb");
    int made = 0, had = 0;
    struct { char name[64]; uint8_t *b; size_t n; } sheets[8] = {{{0}}};
    for (int i = 0; f && i < j->n; i++) {
        struct stat st;
        snprintf(p, sizeof p, "%s/icones/%s.png", j->dir, j->id[i]);
        if (stat(p, &st) == 0 && st.st_size > 0) { had++; continue; }
        int s = 0;
        while (s < 8 && sheets[s].name[0] && strcmp(sheets[s].name, j->sheet[i])) s++;
        if (s == 8) continue;
        if (!sheets[s].name[0]) {
            snprintf(sheets[s].name, sizeof sheets[s].name, "%s", j->sheet[i]);
            sheets[s].b = pak_file(f, j->sheet[i], &sheets[s].n);
        }
        if (!sheets[s].b) continue;
        uint32_t w = 0, h = 0;
        uint8_t *px = anb_icon(sheets[s].b, sheets[s].n, j->anim[i], &w, &h);
        if (px && write_png(p, w, h, px) == 0) made++;
        free(px);
    }
    if (f) fclose(f);
    for (int s = 0; s < 8; s++) free(sheets[s].b);
    fprintf(stderr, "usf: feat icons: %d made, %d already there%s\n", made, had, f ? "" : " (no global_vram.pak)");
    *j->done = 1;
    free(j);
    return NULL;
}

/* from feats.c: starts the cut in the background; *done becomes 1 when it ends */
void feats_icons_start(const char *dir, int n, char (*id)[80], char (*sheet)[64], char (*anim)[64], volatile int *done);
void feats_icons_start(const char *dir, int n, char (*id)[80], char (*sheet)[64], char (*anim)[64], volatile int *done) {
    Job *j = calloc(1, sizeof *j);
    if (!j) { *done = 1; return; }
    snprintf(j->dir, sizeof j->dir, "%s", dir);
    j->n = n; j->id = id; j->sheet = sheet; j->anim = anim; j->done = done;
    pthread_t t;
    if (pthread_create(&t, NULL, run, j) == 0) pthread_detach(t);
    else run(j);
}
