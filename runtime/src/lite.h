/* The Rayman Origins port read a compressed copy of its archive (bundle_PC.lite); Shovel Knight has none. These empty
 * answers keep the shared file code (hle_k32_file.c, hle_crt_io.c) unchanged: no path ever has a compressed copy.
 */
#ifndef LITE_H
#define LITE_H
#include <stddef.h>
#include <stdint.h>

typedef struct Lite Lite;
static inline int lite_path_for(const char *path, char *out, size_t n) { (void)path; (void)out; (void)n; return 0; }
static inline Lite *lite_shared(const char *path) { (void)path; return NULL; }
static inline uint64_t lite_size(Lite *l) { (void)l; return 0; }
static inline int64_t lite_pread(Lite *l, void *buf, uint64_t n, uint64_t off) { (void)l; (void)buf; (void)n; (void)off; return -1; }
#endif
