/* The game's feats (achievements) exported for Station-Z: conquistas.json, kept in step with the game.
 *
 * What it does: the game keeps one flag per feat in the achievement manager at 0xCDCC80 (+0x14 + 4*i, set to 1 by the
 * unlock function 0x470190, read by 0x46FFC0); the definitions are the table at 0xBCA640, 24 bytes each (+8 the icon
 * sheet, +12 the feat's internal name, +20 the campaign: 0 Shovel, 1 Plague, 2 Specter, 3 King, 6 an unused slot).
 * Every 30 frames (from the swap, on the game's thread) the 105 used flags are read; a flag seen set for the first
 * time gets the current time, kept in <export>/estado.txt ("<id> <unix time>" lines), and the file is rewritten.
 * The titles and descriptions are the game's own: its text table loctext/menus.stb, opened and read with the game's
 * functions (0x405720 init, 0x405780 open, 0x405a30 look up "achievement_name_<i+1>" / "achievement_description_<i+1>"),
 * so they come from the player's copy, in the language the game runs in; the game's markup (<f ...>) is dropped.
 * The texts are first read once the title screen was reached (the table is loaded by then).
 * conquistas.json: {"jogo", "versao", "atualizado_em", "conquistas": [{"id", "titulo", "texto", "imagem": null,
 * "imagem_local", "desbloqueada_em"}]}; "imagem_local" names icones/<id>.png when that file exists (feats_icons.c).
 * The id is "<campaign>_<internal name>" (the same name is used in several campaigns). A feat never goes back to
 * locked here, even if a save without it is loaded. Written as .tmp then renamed, from a short-lived thread.
 * The folder: SK_EXPORT_DIR; Android: <data>/export (read by the Station-Z library in the app); PC: the user's
 * Documents (XDG) + /Stationz/shovel-knight-treasure-trove. SK_EXPORT=0 turns it off.
 * The icons are cut at start by feats_icons.c; the file is written again once they are there.
 * What it does not do: the icons themselves (feats_icons.c), the cloud (the Station-Z library, Java), or any toast (the game
 * shows its own when its option is on).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "hle.h"

#define NFEATS 105
#define MGR 0x00CDCC80u
#define DEFS 0x00BCA640u
#define GAMESTATE_MENU_TITLE 289

extern char g_data_dir[];
static char dir[1100];
static int ready, off;
static time_t unlocked[NFEATS];
static char ids[NFEATS][80], sheet[NFEATS][64], anim[NFEATS][64];
static volatile int icons_done;
static int icons_listed;
static char *title[NFEATS], *desc[NFEATS];
static int have_text;

static const char *campaign(uint32_t k) {
    switch (k) { case 0: return "shovel"; case 1: return "plague"; case 2: return "specter"; case 3: return "king"; }
    return "extra";
}

static int mkdirs(const char *path) {
    char p[1200];
    snprintf(p, sizeof p, "%s", path);
    for (char *q = p + 1; *q; q++)
        if (*q == '/') { *q = 0; mkdir(p, 0755); *q = '/'; }
    return mkdir(p, 0755) == 0 || errno == EEXIST ? 0 : -1;
}

static void pick_dir(void) {
    const char *e = getenv("SK_EXPORT_DIR");
    if (e && *e) { snprintf(dir, sizeof dir, "%s", e); return; }
#ifdef __ANDROID__
    snprintf(dir, sizeof dir, "%s/export", g_data_dir);
#else
    char docs[900] = "";
    const char *x = getenv("XDG_DOCUMENTS_DIR"), *home = getenv("HOME");
    if (x && *x) snprintf(docs, sizeof docs, "%s", x);
    else if (home) {                                            /* ~/.config/user-dirs.dirs: XDG_DOCUMENTS_DIR="$HOME/..." */
        char cfg[700], line[600];
        snprintf(cfg, sizeof cfg, "%s/.config/user-dirs.dirs", home);
        FILE *f = fopen(cfg, "r");
        while (f && fgets(line, sizeof line, f)) {
            char *v = strstr(line, "XDG_DOCUMENTS_DIR=\"");
            if (!v || line[0] == '#') continue;
            v += 19;
            v[strcspn(v, "\"")] = 0;
            if (!strncmp(v, "$HOME", 5)) snprintf(docs, sizeof docs, "%s%s", home, v + 5);
            else snprintf(docs, sizeof docs, "%s", v);
        }
        if (f) fclose(f);
        if (!docs[0]) snprintf(docs, sizeof docs, "%s/Documents", home);
    }
    snprintf(dir, sizeof dir, "%s/Stationz/shovel-knight-treasure-trove", docs);
#endif
}

static void load_state(void) {
    char p[1200], id[100];
    long long t;
    snprintf(p, sizeof p, "%s/estado.txt", dir);
    FILE *f = fopen(p, "r");
    while (f && fscanf(f, "%99s %lld", id, &t) == 2)
        for (int i = 0; i < NFEATS; i++) if (!strcmp(ids[i], id)) unlocked[i] = (time_t)t;
    if (f) fclose(f);
}

static void init(void) {
    ready = 1;
    const char *e = getenv("SK_EXPORT");
    if (e && !strcmp(e, "0")) { off = 1; return; }
    for (int i = 0; i < NFEATS; i++) {
        uint32_t d = DEFS + 24u * (uint32_t)i;
        snprintf(ids[i], sizeof ids[i], "%s_%s", campaign(R32(d + 20)), R32(d + 12) ? STR(R32(d + 12)) : "feat");
        snprintf(sheet[i], sizeof sheet[i], "%s", R32(d + 8) ? STR(R32(d + 8)) : "");
        snprintf(anim[i], sizeof anim[i], "%s", R32(d + 12) ? STR(R32(d + 12)) : "");
    }
    pick_dir();
    if (mkdirs(dir)) { fprintf(stderr, "usf: feats: cannot make %s (%s)\n", dir, strerror(errno)); off = 1; return; }
    load_state();
    fprintf(stderr, "usf: feats -> %s\n", dir);
    void feats_icons_start(const char *dir, int n, char (*id)[80], char (*sheet)[64], char (*anim)[64], volatile int *done);
    feats_icons_start(dir, NFEATS, ids, sheet, anim, &icons_done);   /* the icons from the player's copy (feats_icons.c) */
}

/* the game's text, without its markup */
static char *clean(const char *s) {
    size_t n = strlen(s);
    char *o = malloc(n + 1), *q = o;
    if (!o) return NULL;
    for (; *s; s++) {
        if (*s == '<') { const char *z = strchr(s, '>'); if (z) { s = z; continue; } }
        *q++ = *s;
    }
    *q = 0;
    return o;
}

static int read_texts(CPU *c) {
    static uint32_t obj, key;
    if (!obj) {
        obj = gmalloc(0x60);
        key = gmalloc(64);
        memset(HOST(obj), 0, 0x60);
        guest_thiscall(c, obj, 0x00405720u, 0);
        strcpy((char *)HOST(key), "loctext/menus.stb");
        guest_thiscall(c, obj, 0x00405780u, 1, key);
    }
    int got = 0;
    for (int i = 0; i < NFEATS; i++) {
        for (int k = 0; k < 2; k++) {
            snprintf((char *)HOST(key), 64, k ? "achievement_description_%d" : "achievement_name_%d", i + 1);
            uint32_t r = guest_thiscall(c, obj, 0x00405a30u, 1, key);
            const char *s = r ? STR(r) : NULL;
            if (!s || !*s || !strncmp(s, "ERR", 3)) continue;
            char **slot = k ? &desc[i] : &title[i];
            free(*slot);
            *slot = clean(s);
            got += !k;
        }
    }
    return got;
}

static void json_str(FILE *f, const char *s) {
    if (!s) { fputs("null", f); return; }
    fputc('"', f);
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if (ch == '\n') fputs("\\n", f);
        else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}
static void iso(time_t t, char *out, size_t n) {
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(out, n, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

typedef struct { char *path, *data; size_t len; } Job;
static void *writer(void *arg) {
    Job *j = arg;
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.tmp", j->path);
    FILE *f = fopen(tmp, "wb");
    if (f) {
        fwrite(j->data, 1, j->len, f);
        fflush(f);
        fsync(fileno(f));
        fclose(f);
        rename(tmp, j->path);
    }
    free(j->path); free(j->data); free(j);
    return NULL;
}
static void write_async(const char *name, char *data, size_t len) {
    Job *j = malloc(sizeof *j);
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    j->path = strdup(p); j->data = data; j->len = len;
    pthread_t t;
    if (pthread_create(&t, NULL, writer, j) == 0) pthread_detach(t);
    else writer(j);
}

static void write_all(void) {
    char *buf = NULL, ts[32];
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    iso(time(NULL), ts, sizeof ts);
    fprintf(f, "{\n  \"jogo\": \"shovel-knight-treasure-trove\",\n  \"versao\": 1,\n  \"atualizado_em\": \"%s\",\n"
               "  \"conquistas\": [\n", ts);
    for (int i = 0; i < NFEATS; i++) {
        char icon[1300], at[32];
        struct stat st;
        snprintf(icon, sizeof icon, "%s/icones/%s.png", dir, ids[i]);
        fprintf(f, "    {\"id\": \"%s\", \"titulo\": ", ids[i]);
        json_str(f, title[i] ? title[i] : ids[i]);
        fputs(", \"texto\": ", f);
        json_str(f, desc[i]);
        fputs(", \"imagem\": null, \"imagem_local\": ", f);
        if (stat(icon, &st) == 0) fprintf(f, "\"icones/%s.png\"", ids[i]); else fputs("null", f);
        fputs(", \"desbloqueada_em\": ", f);
        if (unlocked[i]) { iso(unlocked[i], at, sizeof at); fprintf(f, "\"%s\"}", at); } else fputs("null}", f);
        fputs(i + 1 < NFEATS ? ",\n" : "\n", f);
    }
    fputs("  ]\n}\n", f);
    fclose(f);
    write_async("conquistas.json", buf, len);
    char *st = NULL;
    size_t sl = 0;
    f = open_memstream(&st, &sl);
    for (int i = 0; i < NFEATS; i++) if (unlocked[i]) fprintf(f, "%s %lld\n", ids[i], (long long)unlocked[i]);
    fclose(f);
    write_async("estado.txt", st, sl);
}

/* from the swap, once a frame */
void feats_frame(CPU *c, uint32_t frame);
void feats_frame(CPU *c, uint32_t frame) {
    if (!ready) init();
    if (off || frame % 30) return;
    int dirty = 0;
    if (!have_text && R32(0x00D3407Cu) == GAMESTATE_MENU_TITLE) {
        int n = read_texts(c);
        int in_save = 0;
        for (int i = 0; i < NFEATS; i++) in_save += R32(MGR + 0x14u + 4u * (uint32_t)i) != 0;
        fprintf(stderr, "usf: feats: %d titles from the game's text; %d unlocked in the game's save\n", n, in_save);
        have_text = 1;
        dirty = 1;
    }
    {   /* SK_FEAT_TEST=<i>: test, the game's own unlock function called for feat i once the texts are read */
        static int tested;
        const char *t = getenv("SK_FEAT_TEST");
        if (t && have_text && !tested && frame > 600) {
            tested = 1;
            guest_call(c, 0x00470190u, CONV_CDECL, 3, (uint32_t)atoi(t), 0u, 0u);
        }
    }
    time_t now = time(NULL);
    for (int i = 0; i < NFEATS; i++)
        if (R32(MGR + 0x14u + 4u * (uint32_t)i) && !unlocked[i]) {
            unlocked[i] = now;
            dirty = 1;
            fprintf(stderr, "usf: feat unlocked: %s (%s)\n", ids[i], title[i] ? title[i] : "?");
        }
    if (icons_done && !icons_listed) { icons_listed = 1; dirty = 1; }  /* the icons are in: name them in the JSON */
    if (dirty && have_text) write_all();
}
