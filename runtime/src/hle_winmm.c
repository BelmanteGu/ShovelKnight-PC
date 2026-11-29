/* winmm.dll's waveOut (the audio output FMOD Ex falls back to when WASAPI and DirectSound are not there) on an SDL3
 * audio stream, and the rest of what the lifted FMOD DLLs import from winmm, msacm32, wsock32, advapi32 and ole32.
 *
 * What it does: one output device. waveOutWrite queues the buffer's bytes on an SDL3 stream in the format FMOD asked
 * for (16-bit PCM or float, any rate; SDL converts) and remembers where the buffer ends; a host thread watches how
 * much SDL has played and marks finished buffers WHDR_DONE, then signals the callback event (CALLBACK_EVENT), which
 * is how FMOD's mixer thread waits. waveIn (recording), ACM codecs, sockets and the registry answer "not available".
 * What it does not do: CALLBACK_FUNCTION / CALLBACK_THREAD notifications (logged; FMOD uses an event).
 */
#include <SDL3/SDL.h>
#include <ctype.h>
#include <pthread.h>
#include <string.h>

#include "hle.h"

uint32_t hle_set_event(uint32_t h);

#define X(name) uint32_t x_##name(CPU *c, uint32_t a)
#define HWO 0x0000A0D0u                                         /* the one device handle */
#define MAXQ 64

static SDL_AudioStream *stream;
static uint32_t cb_event, cb_type;
static uint64_t written;                                        /* bytes queued since open */
static struct { uint32_t hdr; uint64_t end; } q[MAXQ];
static int qn;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t watcher;
static volatile int running;

static void *watch(void *arg) {
    (void)arg;
    while (running) {
        pthread_mutex_lock(&lock);
        if (stream) {
            uint64_t played = written - (uint64_t)SDL_GetAudioStreamQueued(stream);
            int done = 0;
            while (qn && q[0].end <= played) {
                uint32_t h = q[0].hdr;
                W32(h + 16, (R32(h + 16) | 1u) & ~0x10u);      /* WHDR_DONE, no longer WHDR_INQUEUE */
                memmove(q, q + 1, sizeof q[0] * (size_t)--qn);
                done++;
            }
            if (done && cb_type == 0x50000u && cb_event) hle_set_event(cb_event);
        }
        pthread_mutex_unlock(&lock);
        SDL_Delay(2);
    }
    return NULL;
}

X(waveOutGetNumDevs) { (void)c; (void)a; return 1; }
static void caps(uint32_t p, uint32_t size, int wide) {
    uint8_t buf[84] = {0};
    const char *name = "SDL audio";
    buf[4] = 1;
    if (wide) { for (int i = 0; name[i]; i++) buf[8 + 2 * i] = (uint8_t)name[i]; }
    else memcpy(buf + 8, name, strlen(name));
    uint32_t fmt = 0x000FFFFFu, off = wide ? 72 : 40;
    memcpy(buf + off, &fmt, 4);
    buf[off + 4] = 2;                                           /* wChannels */
    memcpy(HOST(p), buf, size < (wide ? 84u : 52u) ? size : (wide ? 84u : 52u));
}
X(waveOutGetDevCapsA) { (void)c; caps(ARG(1), ARG(2), 0); return 0; }
X(waveOutGetDevCapsW) { (void)c; caps(ARG(1), ARG(2), 1); return 0; }
X(waveOutOpen) {                         /* (HWAVEOUT *, device, WAVEFORMATEX *, callback, instance, flags) */
    (void)c;
    uint32_t f = ARG(2), flags = ARG(5);
    uint16_t tag = R16(f), ch = R16(f + 2), bits = R16(f + 14);
    uint32_t rate = R32(f + 4);
    if (tag == 0xFFFE) tag = (uint16_t)R32(f + 24);             /* WAVEFORMATEXTENSIBLE: the SubFormat's first dword */
    SDL_AudioFormat sf = tag == 3 && bits == 32 ? SDL_AUDIO_F32 : bits == 16 ? SDL_AUDIO_S16 : bits == 8 ? SDL_AUDIO_U8 :
                         bits == 32 ? SDL_AUDIO_S32 : 0;
    if (!sf) return 32;                                         /* WAVERR_BADFORMAT */
    if (flags & 1) return 0;                                    /* WAVE_FORMAT_QUERY */
    usf_log("waveOutOpen: %u Hz, %u ch, %u bits, tag %u, callback type %x\n", rate, ch, bits, tag, flags & 0x70000u);
    pthread_mutex_lock(&lock);
    if (!stream) {
        SDL_InitSubSystem(SDL_INIT_AUDIO);
        SDL_AudioSpec spec = {sf, ch, (int)rate};
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (!stream) { pthread_mutex_unlock(&lock); fprintf(stderr, "usf: audio: %s\n", SDL_GetError()); return 1; }
        SDL_ResumeAudioStreamDevice(stream);
    }
    written = 0;
    qn = 0;
    cb_type = flags & 0x70000u;
    cb_event = cb_type == 0x50000u ? ARG(3) : 0;
    if (cb_type && cb_type != 0x50000u) usf_log("waveOutOpen: callback type %x not supported\n", cb_type);
    pthread_mutex_unlock(&lock);
    if (!running) { running = 1; pthread_create(&watcher, NULL, watch, NULL); }
    if (ARG(0)) W32(ARG(0), HWO);
    return 0;
}
X(waveOutClose) {
    (void)c; (void)a;
    pthread_mutex_lock(&lock);
    if (stream) { SDL_DestroyAudioStream(stream); stream = NULL; }
    qn = 0;
    pthread_mutex_unlock(&lock);
    return 0;
}
X(waveOutPrepareHeader) { (void)c; W32(ARG(1) + 16, R32(ARG(1) + 16) | 2u); return 0; }
X(waveOutUnprepareHeader) { (void)c; W32(ARG(1) + 16, R32(ARG(1) + 16) & ~2u); return 0; }
X(waveOutWrite) {                                               /* (hwo, WAVEHDR *, size) */
    (void)c;
    uint32_t h = ARG(1), n = R32(h + 4);
    pthread_mutex_lock(&lock);
    W32(h + 16, (R32(h + 16) & ~1u) | 0x10u);                   /* WHDR_INQUEUE */
    if (stream && n) SDL_PutAudioStreamData(stream, HOST(R32(h)), (int)n);
    written += n;
    if (qn < MAXQ) { q[qn].hdr = h; q[qn].end = written; qn++; }
    else W32(h + 16, R32(h + 16) | 1u);
    pthread_mutex_unlock(&lock);
    return 0;
}
X(waveOutReset) {
    (void)c; (void)a;
    pthread_mutex_lock(&lock);
    if (stream) SDL_ClearAudioStream(stream);
    for (int i = 0; i < qn; i++) W32(q[i].hdr + 16, (R32(q[i].hdr + 16) | 1u) & ~0x10u);
    qn = 0;
    written = 0;
    pthread_mutex_unlock(&lock);
    if (cb_type == 0x50000u && cb_event) hle_set_event(cb_event);
    return 0;
}
X(waveOutGetPosition) {                                         /* (hwo, MMTIME *, size): bytes played */
    (void)c;
    pthread_mutex_lock(&lock);
    uint64_t played = stream ? written - (uint64_t)SDL_GetAudioStreamQueued(stream) : 0;
    pthread_mutex_unlock(&lock);
    W32(ARG(1), 4);                                             /* TIME_BYTES */
    W32(ARG(1) + 4, (uint32_t)played);
    return 0;
}
X(mciSendCommandA) { (void)c; (void)a; return 1; }

/* no recording device */
X(waveInGetNumDevs) { (void)c; (void)a; return 0; }
X(waveInGetDevCapsA) { (void)c; (void)a; return 2; }            /* MMSYSERR_BADDEVICEID */
X(waveInGetDevCapsW) { (void)c; (void)a; return 2; }
X(waveInOpen) { (void)c; (void)a; return 2; }
X(waveInClose) { (void)c; (void)a; return 0; }
X(waveInStart) { (void)c; (void)a; return 0; }
X(waveInReset) { (void)c; (void)a; return 0; }
X(waveInPrepareHeader) { (void)c; (void)a; return 0; }
X(waveInUnprepareHeader) { (void)c; (void)a; return 0; }
X(waveInAddBuffer) { (void)c; (void)a; return 0; }

/* ACM: no codecs (FMOD decodes its own banks) */
X(acmStreamOpen) { (void)c; (void)a; return 512; }              /* ACMERR_NOTPOSSIBLE */
X(acmFormatSuggest) { (void)c; (void)a; return 512; }

/* registry: nothing there */
X(RegOpenKeyExA) { (void)c; if (ARG(4)) W32(ARG(4), 0); return 2; }
X(RegOpenKeyA) { (void)c; if (ARG(2)) W32(ARG(2), 0); return 2; }
X(RegQueryValueExA) { (void)c; (void)a; return 2; }
X(RegEnumKeyA) { (void)c; (void)a; return 259; }               /* ERROR_NO_MORE_ITEMS */

X(PropVariantClear) { (void)c; if (ARG(0)) memset(HOST(ARG(0)), 0, 16); return 0; }
X(CLSIDFromString) { (void)c; if (ARG(1)) memset(HOST(ARG(1)), 0, 16); return 0x800401F3u; }   /* CO_E_CLASSSTRING */
uint32_t u32_CharLowerBuffA(CPU *c, uint32_t a) {
    (void)c;
    char *s = (char *)HOST(ARG(0));
    for (uint32_t i = 0; i < ARG(1); i++) s[i] = (char)tolower((unsigned char)s[i]);
    return ARG(1);
}
