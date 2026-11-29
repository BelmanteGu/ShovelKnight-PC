/* Port settings and the hooks the shared Windows layer (from the Rayman Origins port) asks for.
 *
 * What it does: port_setting reads SK_<KEY> from the environment (e.g. SK_LANG=5 for Portuguese, the index in
 * hle_k32_misc.c's language list). The COM classes the shared CoCreateInstance knows (XAudio2, WMI) do not exist
 * here, and there is no .ini resolution override.
 * What it does not do: a settings file or launcher (later, with the Android build).
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#include "hle.h"

int port_setting(const char *key, int def);
int port_setting(const char *key, int def) {
    char name[64];
    snprintf(name, sizeof name, "SK_%s", key);
    for (char *p = name; *p; p++) *p = (char)toupper((unsigned char)*p);
    const char *v = getenv(name);
    return v ? atoi(v) : def;
}
int usf_auto_resolution(uint32_t *w, uint32_t *h);
int usf_auto_resolution(uint32_t *w, uint32_t *h) { (void)w; (void)h; return 0; }
uint32_t xaudio2_create(uint32_t clsid, uint32_t out);
uint32_t xaudio2_create(uint32_t clsid, uint32_t out) { (void)clsid; (void)out; return 1; }
uint32_t wmi_create(uint32_t clsid, uint32_t out);
uint32_t wmi_create(uint32_t clsid, uint32_t out) { (void)clsid; (void)out; return 1; }
