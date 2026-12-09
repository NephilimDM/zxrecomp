/* zxvideo.dll (Windows) / libzxvideo.so (Linux): the launcher's video player (the gamelist's videos), FFmpeg's own decoders built small (an MP4 file,
 * H.264 and AAC or MP3: build.sh), its sound through SDL 3 (the launcher's SDL3.dll: the launcher starts its audio on
 * its main thread, as SDL asks, pad.py; this only opens a stream on the default device, from its own thread). One
 * text for both systems: their threads, locks and clock in the few lines below.
 *
 *   void  *zxv_open_frames(const char *utf8_path, float volume)        NULL: the file cannot be played
 *   int    zxv_frame(void *v, uint8_t *dst, int cap, int *w, int *h)   the last picture
 *   double zxv_position(void *v)                                       seconds into the file (it loops)
 *   int    zxv_sound(void *v)                                          1: its sound plays (SDL 3), 0: none
 *   void   zxv_close(void *v)
 *
 * A thread reads the file, plays the sound (44.1 kHz stereo, a quarter of a second ahead, into an SDL audio stream)
 * and, when the sound reaches each picture's time (no sound: the clock's), keeps that picture as RGBA at its own size
 * (the launcher draws it on the graphics card): zxv_frame returns its number (0: none yet), sets its size and, when
 * cap holds w * h * 4 bytes, copies it to dst. At the end it starts again from the beginning. Its sound went through
 * Windows's waveOut until 2026-12-04 (the user: SDL 3 as everything else, for Linux too); its pictures could be drawn
 * into a window with GDI for the Tk launcher, gone. A file with sound only plays too, again and again (the launcher's
 * music, launcher_qml/music.m4a, 2026-12-06): zxv_frame stays at 0. */
#ifdef _WIN32
#include <windows.h>
#define EXPORT __declspec(dllexport)
typedef SRWLOCK Lock;
#define LOCK_INIT SRWLOCK_INIT
#define lock_init(l) InitializeSRWLock(l)
#define lock_ex(l) AcquireSRWLockExclusive(l)
#define unlock_ex(l) ReleaseSRWLockExclusive(l)
#define lock_sh(l) AcquireSRWLockShared(l)
#define unlock_sh(l) ReleaseSRWLockShared(l)
#define sleep_ms(n) Sleep(n)
#define sym(m, name) ((void *)GetProcAddress(m, name))
typedef HANDLE Thread;
#else
#define _GNU_SOURCE   /* dladdr */
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#define EXPORT __attribute__((visibility("default")))
typedef pthread_rwlock_t Lock;
#define LOCK_INIT PTHREAD_RWLOCK_INITIALIZER
#define lock_init(l) pthread_rwlock_init(l, NULL)
#define lock_ex(l) pthread_rwlock_wrlock(l)
#define unlock_ex(l) pthread_rwlock_unlock(l)
#define lock_sh(l) pthread_rwlock_rdlock(l)
#define unlock_sh(l) pthread_rwlock_unlock(l)
#define sleep_ms(n) usleep((n) * 1000)
#define sym(m, name) dlsym(m, name)
typedef pthread_t Thread;
#endif
#include <stdint.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
#include <SDL3/SDL_audio.h>

/* FFmpeg 7.1.1 builds aom_film_grain.c for HEVC only, but H.264's SEI code frees its film grain with this: none is
 * ever made without HEVC (its parser is HEVC's), so there is nothing to free */
void ff_aom_uninit_film_grain_params(void *s) { (void)s; }

#define RATE 44100
#define AHEAD (RATE / 4)   /* sample frames of sound kept queued: the file is read on until there are this many */

/* SDL 3, loaded at run time: the launcher's copy (already loaded for its controller), else the one next to this
 * library */
static struct {
    int tried, ok;
    __typeof__(SDL_OpenAudioDeviceStream) *OpenAudioDeviceStream;
    __typeof__(SDL_ResumeAudioStreamDevice) *ResumeAudioStreamDevice;
    __typeof__(SDL_PutAudioStreamData) *PutAudioStreamData;
    __typeof__(SDL_GetAudioStreamQueued) *GetAudioStreamQueued;
    __typeof__(SDL_SetAudioStreamGain) *SetAudioStreamGain;
    __typeof__(SDL_DestroyAudioStream) *DestroyAudioStream;
} sdl;
static Lock sdl_lock = LOCK_INIT;

static int sdl_load(void) {
    lock_ex(&sdl_lock);
    if (!sdl.tried) {
#ifdef _WIN32
        HMODULE m = GetModuleHandleA("SDL3.dll"), self = NULL;
        sdl.tried = 1;
        if (!m && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     (LPCSTR)&sdl_load, &self)) {
            char path[MAX_PATH], *slash;
            GetModuleFileNameA(self, path, MAX_PATH);
            if ((slash = strrchr(path, '\\')) != NULL) {
                slash[1] = 0;
                strncat(path, "SDL3.dll", MAX_PATH - strlen(path) - 1);
                m = LoadLibraryA(path);
            }
        }
        if (!m) m = LoadLibraryA("SDL3.dll");
#else
        void *m = dlopen("libSDL3.so.0", RTLD_NOW | RTLD_NOLOAD);
        Dl_info self;
        sdl.tried = 1;
        if (!m && dladdr((void *)&sdl_load, &self) && self.dli_fname) {
            char path[4096], *slash;
            snprintf(path, sizeof path - 16, "%s", self.dli_fname);
            if ((slash = strrchr(path, '/')) != NULL) {
                strcpy(slash + 1, "libSDL3.so.0");
                m = dlopen(path, RTLD_NOW);
            }
        }
        if (!m) m = dlopen("libSDL3.so.0", RTLD_NOW);
#endif
        if (m) {
#define GET(f) (sdl.f = (__typeof__(sdl.f))sym(m, "SDL_" #f))
            sdl.ok = GET(OpenAudioDeviceStream) && GET(ResumeAudioStreamDevice)
                  && GET(PutAudioStreamData) && GET(GetAudioStreamQueued) && GET(SetAudioStreamGain)
                  && GET(DestroyAudioStream);
#undef GET
        }
    }
    unlock_ex(&sdl_lock);
    return sdl.ok;
}

typedef struct {
    Thread thread;
    volatile int stop;
    char *path;
    float volume;
    double position;             /* the last picture's time in the file (sound only: the sound's) */
    /* sound */
    SDL_AudioStream *as;
    int64_t written;             /* sample frames put into the stream */
    double audio_start;          /* the (looped) time of the first sample put */
    int audio_started;
    double t0;                   /* the clock when there is no sound: its start */
    /* the last picture, RGBA at its own size, and its number (the thread writes, zxv_frame reads) */
    Lock lock;
    uint8_t *frame;
    int fw, fh;
    int serial;
} Player;

static double seconds(void) {   /* a steady clock */
#ifdef _WIN32
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    return (double)now.QuadPart / freq.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
#endif
}

static double wall(Player *p) {
    return seconds() - p->t0;
}

static int64_t queued(Player *p) {   /* sample frames in the stream not yet taken by the sound device */
    int bytes = p->as ? sdl.GetAudioStreamQueued(p->as) : 0;
    return bytes > 0 ? bytes / 4 : 0;
}

static double clock_now(Player *p) {   /* seconds into the play (loops add up): the sound's, else the wall's */
    if (p->as && p->audio_started)
        return p->audio_start + (double)(p->written - queued(p)) / RATE;
    return wall(p);
}

static void add_sound(Player *p, const int16_t *s, int n, double t) {
    if (!p->audio_started) {
        p->audio_start = t;
        p->audio_started = 1;
    }
    if (sdl.PutAudioStreamData(p->as, s, n * 4))
        p->written += n;
}

static void keep(Player *p, AVFrame *f, struct SwsContext **sws, uint8_t **rgb, int *size_w, int *size_h) {
    int w = f->width & ~1, h = f->height & ~1;   /* its own size: the graphics card scales it */
    if (w != *size_w || h != *size_h) {
        sws_freeContext(*sws);
        *sws = sws_getContext(f->width, f->height, f->format, w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, NULL, NULL, NULL);
        av_free(*rgb);
        *rgb = av_malloc((size_t)w * h * 4);
        *size_w = w, *size_h = h;
    }
    if (!*sws || !*rgb) return;
    uint8_t *dst[1] = { *rgb };
    int stride[1] = { w * 4 };
    sws_scale(*sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, dst, stride);
    lock_ex(&p->lock);
    if (w != p->fw || h != p->fh) {
        free(p->frame);
        p->frame = malloc((size_t)w * h * 4);
        p->fw = w, p->fh = h;
    }
    if (p->frame) {
        memcpy(p->frame, *rgb, (size_t)w * h * 4);
        p->serial++;
    }
    unlock_ex(&p->lock);
}

static void play(Player *p) {
    AVFormatContext *fmt = NULL;
    AVCodecContext *vc = NULL, *ac = NULL;
    SwrContext *swr = NULL;
    struct SwsContext *sws = NULL;
    uint8_t *rgb = NULL;
    int size_w = 0, size_h = 0;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *f = av_frame_alloc();
    int16_t *pcm = NULL;
    int pcm_cap = 0;
    double loop = 0, last = 0;   /* the time the loops so far add, the last time read */

    if (avformat_open_input(&fmt, p->path, NULL, NULL) < 0 || avformat_find_stream_info(fmt, NULL) < 0) goto done;
    const AVCodec *vd = NULL, *ad = NULL;
    int vi = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &vd, 0);
    int ai = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, vi, &ad, 0);
    if (vi < 0 && ai < 0) goto done;
    if (vi >= 0) {   /* none: sound only (the launcher's music, an .m4a), no pictures */
        vc = avcodec_alloc_context3(vd);
        avcodec_parameters_to_context(vc, fmt->streams[vi]->codecpar);
        vc->thread_count = 2;
        if (avcodec_open2(vc, vd, NULL) < 0) goto done;
    }
    if (ai >= 0) {   /* its sound: decoded, made 44.1 kHz stereo, into SDL's default device (none: the wall clock) */
        ac = avcodec_alloc_context3(ad);
        avcodec_parameters_to_context(ac, fmt->streams[ai]->codecpar);
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, RATE };
        if (sdl_load())   /* fails when SDL's audio was not started (no SDL3.dll, no sound device): silent */
            p->as = sdl.OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (!p->as || avcodec_open2(ac, ad, NULL) < 0
            || swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, RATE, &ac->ch_layout, ac->sample_fmt,
                                   ac->sample_rate, 0, NULL) < 0 || swr_init(swr) < 0) {
            avcodec_free_context(&ac);
            swr_free(&swr);
            if (p->as) sdl.DestroyAudioStream(p->as);
            p->as = NULL;
            ai = -1;
        } else {
            sdl.SetAudioStreamGain(p->as, p->volume);
            sdl.ResumeAudioStreamDevice(p->as);   /* a device stream starts paused */
        }
    }
    if (vi < 0 && ai < 0) goto done;   /* sound only, and no sound device: nothing to play (nor to read in a loop) */
    p->t0 = seconds();

    /* the pictures decoded and waiting for their time (the file read on meanwhile, so that the sound never runs out) */
    enum { QN = 32 };
    AVFrame *q[QN];
    double q_due[QN], q_t[QN];
    int qh = 0, qn = 0;
    while (!p->stop) {
        while (qn) {   /* the pictures whose time has come: the last of them kept, those before dropped */
            double now = clock_now(p);
            if (now < q_due[qh] - 0.004) break;
            int newer = qn > 1 && now >= q_due[(qh + 1) % QN] - 0.004;
            if (!newer) {
                keep(p, q[qh], &sws, &rgb, &size_w, &size_h);
                p->position = q_t[qh];
            }
            av_frame_free(&q[qh]);
            qh = (qh + 1) % QN, qn--;
        }
        if (qn == QN || (p->as && queued(p) > AHEAD)) {   /* enough read ahead: the pictures' turn */
            sleep_ms(2);
            continue;
        }
        if (av_read_frame(fmt, pkt) < 0) {   /* the end: from the start again, the clock going on */
            loop += last;
            if (av_seek_frame(fmt, -1, 0, AVSEEK_FLAG_BACKWARD) < 0) break;
            if (vc) avcodec_flush_buffers(vc);
            if (ac) avcodec_flush_buffers(ac);
            continue;
        }
        AVStream *st = fmt->streams[pkt->stream_index];
        if (pkt->stream_index == vi && avcodec_send_packet(vc, pkt) >= 0) {
            while (!p->stop && qn < QN && avcodec_receive_frame(vc, f) >= 0) {
                double t = f->best_effort_timestamp == AV_NOPTS_VALUE ? last : f->best_effort_timestamp * av_q2d(st->time_base);
                if (t > last) last = t;
                int i = (qh + qn) % QN;
                q[i] = av_frame_clone(f);
                q_due[i] = loop + t, q_t[i] = t;
                qn++;
                av_frame_unref(f);
            }
        } else if (pkt->stream_index == ai && avcodec_send_packet(ac, pkt) >= 0) {
            while (!p->stop && avcodec_receive_frame(ac, f) >= 0) {
                double t = f->best_effort_timestamp == AV_NOPTS_VALUE ? last : f->best_effort_timestamp * av_q2d(st->time_base);
                int n = swr_get_out_samples(swr, f->nb_samples);
                if (n > pcm_cap) {
                    av_free(pcm);
                    pcm = av_malloc((size_t)n * 4);
                    pcm_cap = n;
                }
                uint8_t *out[1] = { (uint8_t *)pcm };
                n = swr_convert(swr, out, n, (const uint8_t **)f->extended_data, f->nb_samples);
                if (n > 0) add_sound(p, pcm, n, loop + t);
                if (t > last) last = t;
                if (vi < 0) p->position = t;   /* sound only: the sound's time (read a quarter of a second ahead) */
            }
        }
        av_packet_unref(pkt);
    }
    while (qn) {
        av_frame_free(&q[qh]);
        qh = (qh + 1) % QN, qn--;
    }
done:
    if (p->as) sdl.DestroyAudioStream(p->as);   /* its device closed with it */
    p->as = NULL;
    av_free(pcm);
    av_free(rgb);
    sws_freeContext(sws);
    swr_free(&swr);
    av_frame_free(&f);
    av_packet_free(&pkt);
    avcodec_free_context(&vc);
    avcodec_free_context(&ac);
    avformat_close_input(&fmt);
}
#ifdef _WIN32
static DWORD WINAPI run(LPVOID arg) { play(arg); return 0; }
#else
static void *run(void *arg) { play(arg); return NULL; }
#endif

EXPORT void *zxv_open_frames(const char *path, float volume) {
    AVFormatContext *probe = NULL;   /* checked here, so that a file that cannot be played says so at once */
    av_log_set_level(AV_LOG_ERROR);   /* FFmpeg's warnings (a launcher started from a terminal) */
    if (avformat_open_input(&probe, path, NULL, NULL) < 0) return NULL;
    int ok = avformat_find_stream_info(probe, NULL) >= 0 && (av_find_best_stream(probe, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0) >= 0
                                                            || av_find_best_stream(probe, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0) >= 0);
    avformat_close_input(&probe);
    if (!ok) return NULL;
    Player *p = calloc(1, sizeof *p);
    lock_init(&p->lock);
    p->volume = volume < 0 ? 0 : volume > 1 ? 1 : volume;
    p->path = strdup(path);
#ifdef _WIN32
    p->thread = CreateThread(NULL, 0, run, p, 0, NULL);
#else
    if (pthread_create(&p->thread, NULL, run, p)) {
        free(p->path);
        free(p);
        return NULL;
    }
#endif
    return p;
}

EXPORT int zxv_frame(void *v, uint8_t *dst, int cap, int *w, int *h) {
    Player *p = v;
    int serial;
    if (!p) return 0;
    lock_sh(&p->lock);
    serial = p->serial;
    if (w) *w = p->fw;
    if (h) *h = p->fh;
    if (dst && p->frame && cap >= p->fw * p->fh * 4) memcpy(dst, p->frame, (size_t)p->fw * p->fh * 4);
    unlock_sh(&p->lock);
    return serial;
}

EXPORT double zxv_position(void *v) {
    return v ? ((Player *)v)->position : 0;
}

EXPORT int zxv_sound(void *v) {
    return v && ((Player *)v)->as && ((Player *)v)->audio_started;
}

EXPORT void zxv_close(void *v) {
    Player *p = v;
    if (!p) return;
    __atomic_store_n(&p->stop, 1, __ATOMIC_SEQ_CST);
#ifdef _WIN32
    WaitForSingleObject(p->thread, 5000);
    CloseHandle(p->thread);
#else
    pthread_join(p->thread, NULL);
#endif
    free(p->path);
    free(p->frame);
    free(p);
}
