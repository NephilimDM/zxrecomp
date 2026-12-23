/* zxrecomp runtime: the ZX Spectrum 48K around a translated program (Windows, through SDL 3:
 * sdlx.h). Video: display file rendered once per frame, shown through video.c (OpenGL shaders,
 * GDI if unavailable) in SDL's window. Sound: beeper edges -> SDL's audio stream, which also
 * paces the game at 50 frames per second. Input: keyboard, plus a game controller (any SDL
 * knows: Xbox, PlayStation, Switch...) or arrows + right Ctrl as the joystick named in
 * game.toml [pad].
 *
 *   game.exe                         play
 *   game-test.exe --test N [--input keys.bin] [--trace FROM TO]
 *       headless: one line per frame (CRC of RAM + registers) for verify.py;
 *       keys.bin holds the 8 keyboard half-rows to apply after each frame.
 *   game-test.exe --test N --rzx replay.bin | --state state.bin
 *       a recorded game replayed (private/scripts/rzx_replay.py), or a start from a saved moment
 *   game-test.exe --check-shaders    compile every shader in shaders\ and report */
#define WIN32_LEAN_AND_MEAN
#include "plat.h"   /* Windows or Linux: what the runtime asks of the system itself */
#if defined(__TINYC__) && !defined(_WIN32)
void *__dso_handle = &__dso_handle;   /* glibc's atexit names it; gcc's crtbegin.o has it, TinyCC 0.9.27 links none */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "z80.h"
#include "video.h"
#include "sdlx.h"

Pair af, bc, de, hl, ix, iy, af2, bc2, de2, hl2;
uint16_t sp, pc;
uint8_t rI, R7, IFF, IM;
uint32_t Rc;
uint64_t T, next_int;
uint8_t mem[65536];
uint8_t sz53p_tab[256];

#define BORDER_MAX 48
#define BORDER border_px       /* F6: 48 full (a TV's), 32 mini, 0 none; zxrecomp.ini border= */
#define SW (256 + 2 * BORDER)  /* the frame: screen and border */
#define SH (192 + 2 * BORDER)
#define SCALE 3
#define RATE 44100
#define SAMPLES 882            /* RATE / 50 */
#define NBUF 4                 /* frames of sound queued at most: the game waits for the stream below that */
#define MAXEV 16384
#define VOLUME 6000

static const uint32_t palette[16] = {   /* 0xAARRGGBB, opaque: some shaders read alpha */
    0xFF000000, 0xFF0000D7, 0xFFD70000, 0xFFD700D7, 0xFF00D700, 0xFF00D7D7, 0xFFD7D700, 0xFFD7D7D7,
    0xFF000000, 0xFF0000FF, 0xFFFF0000, 0xFFFF00FF, 0xFF00FF00, 0xFF00FFFF, 0xFFFFFF00, 0xFFFFFFFF };

/* Spectrum half-rows (port address bits 8-15) x 5 keys; up to 2 PC keys each (SDL key codes: by the
 * key's label in the keyboard's layout, as Windows' VK codes were). */
static const SDL_Keycode keymap[8][5][2] = {
    { {SDLK_LSHIFT, SDLK_RSHIFT}, {SDLK_Z}, {SDLK_X}, {SDLK_C}, {SDLK_V} },
    { {SDLK_A}, {SDLK_S}, {SDLK_D}, {SDLK_F}, {SDLK_G} },
    { {SDLK_Q}, {SDLK_W}, {SDLK_E}, {SDLK_R}, {SDLK_T} },
    { {SDLK_1}, {SDLK_2}, {SDLK_3}, {SDLK_4}, {SDLK_5} },
    { {SDLK_0}, {SDLK_9}, {SDLK_8}, {SDLK_7}, {SDLK_6} },
    { {SDLK_P}, {SDLK_O}, {SDLK_I}, {SDLK_U}, {SDLK_Y} },
    { {SDLK_RETURN, SDLK_KP_ENTER}, {SDLK_L}, {SDLK_K}, {SDLK_J}, {SDLK_H} },
    { {SDLK_SPACE}, {SDLK_LCTRL}, {SDLK_M}, {SDLK_N}, {SDLK_B} },
};

/* Joystick (a game controller, or arrows + right Ctrl) -> the game's interface (game_joystick).
 * Keyboard joysticks press keys (row*8+bit) for left, right, down, up, fire; type 4 ("keys")
 * presses the ones [pad] names for each direction (game_joy_key), for games without joystick. */
enum { J_LEFT = 1, J_RIGHT = 2, J_DOWN = 4, J_UP = 8, J_FIRE = 16 };
static const uint8_t joy_keys[4][5] = {
    { 0 },                                         /* Kempston: port $1F instead */
    { 4*8+4, 4*8+3, 4*8+2, 4*8+1, 4*8+0 },         /* Sinclair 1: 6 7 8 9 0 */
    { 3*8+0, 3*8+1, 3*8+2, 3*8+3, 3*8+4 },         /* Sinclair 2: 1 2 3 4 5 */
    { 3*8+4, 4*8+2, 4*8+4, 4*8+3, 4*8+0 },         /* Cursor: 5 8 6 7 0 */
};
static const WORD pad_buttons[8] = { XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
    XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK };

static SDL_Window *wnd;
static SDL_Gamepad *pad;   /* the first controller connected */
static int gl_ok;
static int border_px = 32;
static const char *border_name(void) { return border_px == 48 ? "full" : border_px ? "mini" : "none"; }
static uint32_t pix[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];
static uint8_t border, keyrow[8], kempston, rows_read;   /* rows_read: the keyrows the game has looked at since the last frame (a bit each) */
unsigned frame_no;   /* z80.h: game.toml's expressions may read it */
static unsigned test_frames, trace_from, trace_to;
static const char *dump_path;
/* --report (trace build): per instruction, [0] screen bytes written, [1] pixels it turned on,
 * [2] attribute writes, [3] of those, onto a cell with pixels drawn since its last attribute
 * write. clash_report.py turns this into candidates for game.toml [clash]. */
static uint32_t (*report)[4];
static uint8_t drawn[768];
static unsigned shot_frame, shot_every, shot_from;   /* --shot N PREFIX: frame N as PREFIX-orig.bmp and PREFIX-fix.bmp;
                                             --shot-every N PREFIX: every Nth frame, PREFIX-<frame>-orig.bmp...;
                                             --shot-from M: frames M to N drawn too, unsaved (the scene's birds fly) */
static unsigned save_at;   /* --save-at F (test runs): a state saved at frame F's end, in the slot (--load-state's, else 1) */
static const char *shot_prefix;
static FILE *test_in;
static FILE *pad_in;        /* --pad FILE (test runs): the controller instead of the keys: an XINPUT_GAMEPAD (12 bytes) a frame */
int rzx_on;                 /* --rzx: a recording replayed (load_rzx, rzx_irq, io_in) */
uint32_t rzx_end;           /* the R count at which the recording's frame ends (LD R,A moves it with R) */
int contention = 1;         /* the ULA's contention (z80.h): --no-contention turns it off (verify.py's Simulator) */
uint8_t ct_delay[FRAME_T + 256];
uint64_t rzx_t0;
static uint64_t rzx_f0;   /* a replay: the T-state the frame that ends started at (border_map) */
static void ct_init(void) {   /* SkoolKit's DELAYS_48K: on the screen's 192 lines, 16 times in their first 128 T-states,
                                 waits of 6 5 4 3 2 1 0 0 from T-state 14335 */
    for (int row = 64; row < 256; row++)
        for (int i = 0; i < 16; i++)
            for (int k = 0; k < 6; k++) ct_delay[row * 224 - 1 + i * 8 + k] = (uint8_t)(6 - k);
}
static uint8_t *rzx_data;
static long rzx_len, rzx_pos, rzx_in, rzx_in_end;
static uint32_t rzx_frame;
/* --reads FILE (test runs): a recording's key reads in order (private/scripts/rzx_keys.py: port, value, frame; 7 bytes
   each), each keyboard read of the game given the next one for that half-row: another machine's recording played here
   (Head over Heels recorded on a 128K). A read that finds none of its row in the next 16 is a miss: nothing pressed */
static uint8_t *reads_data;
static long reads_n, reads_pos, reads_xpos, reads_miss;
static FILE *reads_log;
static long reads_shift_at, reads_shift;
static uint8_t *sync_data;
static long sync_n, sync_len, reads_synced;
#define SYNC_HEAD (2 + sync_len * 2)   /* the count of addresses, the addresses */
#define SYNC_AT(j) (sync_data + SYNC_HEAD + (j) * (4 + sync_len))
#define SYNC_READ(j) (long)(SYNC_AT(j)[0] | SYNC_AT(j)[1] << 8 | SYNC_AT(j)[2] << 16 | (long)SYNC_AT(j)[3] << 24)
#define READ_PORT(k) (reads_data[(k) * 7] | reads_data[(k) * 7 + 1] << 8)
#define READ_EXTRA(k) (reads_data[(k) * 7 + 6] >> 7)
static SDL_AudioStream *aout;
static int aout_max = (NBUF - 1) * SAMPLES;   /* samples queued at most before the game waits (open_audio) */
static int64_t ev_t[MAXEV];     /* beeper edges: T-state, new level */
static uint8_t ev_v[MAXEV], speaker, aud_level;
static float ev_p[MAXEV];       /* ... and where it comes from ([audio] pan, the Stereo option) */
static int nev;

#ifdef _WIN32
static HWND hwnd(void) {   /* SDL's window's own handle: message boxes, GDI */
    return wnd ? (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(wnd), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL) : NULL;
}
#endif
static void die(const char *msg) {
    fprintf(stderr, "%s\n", msg);
#ifdef _WIN32
    if (!test_frames) MessageBoxA(hwnd(), msg, game_title, MB_ICONERROR);
#endif
    exit(1);
}

#define X(f) __typeof__(sdl_##f) sdl_##f;   /* sdlx.h: SDL's functions, from SDL3.dll */
SDL_FUNCS
#undef X
int sdl_load(void) {
    char path[MAX_PATH];
    HMODULE m;
    video_beside(SDL_LIB, path);
    if (!(m = LoadLibraryA(path))) return 0;
#define X(f) if (!(*(FARPROC *)&sdl_##f = GetProcAddress(m, #f))) return 0;
    SDL_FUNCS
#undef X
    return 1;
}
void bad_pc(uint16_t a) {
    char s[128];
    if (bank_in && a >= 0xC000)   /* find_entries.ps1 reads the three */
        sprintf(s, "No translated code at $%04X in the bank.\nAdd it to [bank] entries in game.toml.", a);
    else if (ovl_cur && a >= game_ovl_lo && a <= game_ovl_hi)
        sprintf(s, "No translated code at $%04X in overlay %d.\nAdd 0x%X%04X to overlay_entries in game.toml.", a, ovl_cur, ovl_cur, a);
    else
        sprintf(s, "No translated code at $%04X.\nAdd it to entry_points in game.toml.", a);
    die(s);
}
/* overlay: the version whose bytes memory holds most of (more than half), after a load, a state, the start; the virtual
 * tape then goes on past its block (after a state the game's next search starts there, as without one) */
int ovl_cur;
static unsigned vtape_pos;
void ovl_pick(void) {
    unsigned best = 0, best_n = 1;
    ovl_cur = 0;
    for (int k = 0; k < game_ovl_count; k++) {
        unsigned same = 0, n = game_ovl_len[k];
        const unsigned char *b = game_vtape + game_ovl_src[k];
        for (unsigned i = 0; i < n; i++) same += mem[(uint16_t)(game_ovl_lo + i)] == b[i];
        if (same * 2 > n && (uint64_t)same * best_n > (uint64_t)best * n) { best = same; best_n = n; ovl_cur = k + 1; }
    }
    if (ovl_cur) vtape_pos = game_ovl_src[ovl_cur - 1] + game_ovl_len[ovl_cur - 1] + 1;   /* past the checksum */
}
int ovl_code(uint16_t a) {
    unsigned i = (unsigned)(a - game_ovl_lo), stride = (unsigned)(game_ovl_hi - game_ovl_lo + 8) / 8;
    return ovl_cur && game_ovl_map[(ovl_cur - 1) * stride + i / 8] >> (i & 7) & 1;
}
void smc_hit(uint16_t a, uint8_t v) {
    char s[160];
    if (bank_in && a >= 0xC000 && !(game_bank_map[(a - 0xC000) >> 3] >> (a & 7) & 1)) return;   /* the bank's data */
    sprintf(s, "The program rewrote its own code at $%04X (with $%02X).\nList it under [smc] in game.toml.", a, v);
    die(s);
}
static uint16_t cur_pc;   /* trace builds: the instruction running (for --report) */
uint16_t watch_lo, watch_hi;   /* --watch lo hi: count the writes into [lo, hi) per instruction */
static uint32_t (*watch)[2];
void watch_write(uint16_t a, uint8_t v) {
    if (!watch) return;
    watch[cur_pc][0]++;
    for (uint8_t set = (uint8_t)(v & ~mem[a]); set; set &= set - 1) watch[cur_pc][1]++;
}
void trace(uint16_t a) {
    cur_pc = a;
    if (frame_no >= trace_from && frame_no < trace_to)
        printf("%04x %04x %04x %04x %04x %04x %04x %04x %llu\n", a, rAF, rBC, rDE, rHL, rIX, rIY, rSP,
               (unsigned long long)T);
}

/* ---- music on an instrument (F7, for games with [audio] in game.toml) ----
 * [audio.notes] marks the instructions where the game's music starts a note, with C
 * expressions for each voice's pitch (Hz) and length (T-states); [audio] mute marks the
 * music's own OUTs, whose beeper edges are left out while an instrument plays. Sound effects
 * stay on the beeper. Notes are mixed into the same frame as the beeper, by T-state. */
enum { INSTR_BEEPER, INSTR_PIANO, INSTR_SYNTH, INSTR_GUITAR, INSTRUMENTS };
static const char *const instr_names[INSTRUMENTS] = { "beeper", "piano", "synth", "guitar" };
static int instrument;
static int ay_music;   /* [bank]: the Music option on AY: the game's 128K flag on, its music on the AY */
/* the Stereo option (the game's menu, its ini, the launcher; off at first: one speaker, as the Spectrum's): the voices
 * of one [audio] notes entry spread across and the drums placed as on a record, the beeper in the middle; the user,
 * 2026-12-13: 60% of the way to each side, then 70% for everything, then the beeper 80% and the synth 70% */
static int stereo;
#define STEREO_WIDTH 0.7   /* the synth: its voices, its drums and the effects it draws placed ([audio] pan) */
#define BEEPER_WIDTH 0.8   /* the beeper's sounds placed where they happen ([audio] pan): at the screen's edge the far side
                              at a fifth (the user: on the beeper the stereo is heard less, the music on the same speaker) */
static double side(double g, int c) {   /* g -1 left .. 1 right, already widened: channel c's share, the far side quieter,
                                           none louder */
    return c ? (g < 0 ? 1 + g : 1) : (g > 0 ? 1 - g : 1);
}
static void pan_add(double *m, double s, double g) { m[0] += s * side(g, 0); m[1] += s * side(g, 1); }
/* [audio] pan: where the sounds the game starts from an instruction come from (the player's x, a fighter's). The
 * beeper's edges keep it while they come close together; a new sound after a pause of PAN_GAP with no pan of its own
 * (the music) is in the middle; an effect drawn within PAN_GAP of it takes it too */
#define PAN_GAP 175000   /* 50 ms in T-states */
#define PAN_GLIDE 0.0045 /* a change of place while the speaker is up eased over about 5 ms: no click */
static double pan_cur;
static int64_t pan_t = -PAN_GAP, edge_t = -PAN_GAP;
double audio_place[8];
void audio_pan(double place) { pan_cur = place < -1 ? -1 : place > 1 ? 1 : place; pan_t = (int64_t)T; }
uint8_t audio_mute;
#define MAXNOTE 512
#define NVOICE 4
#define HOLD 350000        /* legato: the same pitch again within 0.1 s carries the note on */
#define MUSIC_VOLUME 7000
#define PI 3.14159265358979
typedef struct { int64_t t; float hz, pan; uint32_t len; uint8_t voice, legato, sfx, placed; } Note;   /* sfx: an effect, hz
                                                                    its parameter; placed: pan says where (audio_pan) */
#define KS_MAX 1024        /* guitar: string delay line, enough for 43 Hz */
typedef struct {
    double hz, ph[6], lp;
    int64_t start, end;
    int on;
    double ks[KS_MAX], ap_c, ap_x, ap_y;   /* guitar: the string, its tuning allpass */
    int ks_n, ks_pos;
} Voice;
static Note notes[MAXNOTE];
static int nnotes;
static Voice voices[NVOICE];
void audio_note(int voice, double hz, double len, int legato) {
    pan_cur = 0;   /* the music ([audio] notes), on the beeper too: in the middle, not where the last effect was */
    pan_t = (int64_t)T;
    if (!instrument || voice < 0 || voice >= NVOICE || nnotes >= MAXNOTE) return;
    notes[nnotes].t = (int64_t)T;
    notes[nnotes].hz = (float)hz;
    notes[nnotes].len = (uint32_t)len;
    notes[nnotes].voice = (uint8_t)voice;
    notes[nnotes].sfx = 0;
    notes[nnotes++].legato = (uint8_t)legato;
}

/* Sound effects drawn instead of the beeper's ([audio.effects]): a laser zap, explosions, a
 * rocket engine, drums. A rumble goes on while the game keeps calling for it. */
enum { SFX_LASER = 1, SFX_EXPLOSION, SFX_BIG_EXPLOSION, SFX_RUMBLE, SFX_KICK, SFX_SNARE, SFX_TOM, SFX_HAT, SFX_MACHINE_KICK, SFX_MACHINE_SNARE };
typedef struct { int kind; int64_t start, end; double param, ph, ph2, lp, lp2, place; uint32_t rnd; } Sfx;
#define NSFX 6
static Sfx sfx[NSFX];
uint8_t audio_muting;   /* between [audio] mute_on and mute_off instructions */
void audio_sfx(int kind, double param) {
    if (!instrument || nnotes >= MAXNOTE) return;
    memset(&notes[nnotes], 0, sizeof notes[nnotes]);
    notes[nnotes].t = (int64_t)T;
    notes[nnotes].hz = (float)param;
    if ((int64_t)T - pan_t < PAN_GAP) { notes[nnotes].pan = (float)pan_cur; notes[nnotes].placed = 1; }
    notes[nnotes++].sfx = (uint8_t)kind;
}
static double sfx_place(int kind) {   /* Stereo: the kick in the middle, the snare a little left, the toms and the hat right */
    return kind == SFX_SNARE || kind == SFX_MACHINE_SNARE ? -0.5 : kind == SFX_TOM ? 0.35 : kind == SFX_HAT ? 0.7 : 0;
}
static void sfx_event(const Note *n) {
    Sfx *s = NULL;
    for (int i = 0; i < NSFX && n->sfx == SFX_RUMBLE; i++)   /* the engine still running: keep it on */
        if (sfx[i].kind == SFX_RUMBLE && n->t < sfx[i].end + HOLD) {
            sfx[i].end = n->t + HOLD;
            sfx[i].param = n->hz;
            if (n->placed) sfx[i].place = n->pan * STEREO_WIDTH;
            return;
        }
    for (int i = 0; i < NSFX && !s; i++)
        if (!sfx[i].kind) s = &sfx[i];
    if (!s) {   /* all busy: the oldest makes way */
        s = &sfx[0];
        for (int i = 1; i < NSFX; i++) if (sfx[i].start < s->start) s = &sfx[i];
    }
    memset(s, 0, sizeof *s);
    s->kind = n->sfx;
    s->start = n->t;
    s->end = n->t + HOLD;
    s->param = n->hz;
    s->place = n->placed ? n->pan * STEREO_WIDTH : sfx_place(n->sfx) * STEREO_WIDTH;   /* widened */
    s->rnd = 0x9E3779B9u ^ (uint32_t)n->t;
}
static double noise(uint32_t *r) { *r ^= *r << 13; *r ^= *r >> 17; *r ^= *r << 5; return (*r >> 8) / 8388608.0 - 1; }
static double sfx_sample(Sfx *s, int64_t now) {
    double t = (now - s->start) / 3500000.0, f, a, env;
    if (now < s->start) return 0;
    if (s->kind == SFX_LASER) {   /* a zap falling from 2.4 kHz to 350 Hz */
        if (t > 0.25) { s->kind = 0; return 0; }
        f = 350 + 2100 * exp(-t / 0.035);
        s->ph += f / RATE;
        s->ph -= floor(s->ph);
        return ((s->ph < 0.5 ? 0.5 : -0.5) + 0.5 * sin(2 * PI * s->ph)) * exp(-t / 0.05) * 0.5;
    }
    if (s->kind == SFX_EXPLOSION || s->kind == SFX_BIG_EXPLOSION) {   /* noise, a closing low-pass, a falling thump */
        double big = s->kind == SFX_BIG_EXPLOSION ? 2.0 : 1.0;
        if (t > big) { s->kind = 0; return 0; }
        f = 120 + 3500 * exp(-t / (0.08 * big));
        a = 1 - exp(-2 * PI * f / RATE);
        s->lp += a * (noise(&s->rnd) - s->lp);
        s->ph += (40 + 60 * exp(-t / 0.08)) / RATE;
        env = (t < 0.003 ? t / 0.003 : 1) * exp(-t / (0.16 * big));
        return (s->lp * 1.6 * env + sin(2 * PI * s->ph) * 0.5 * exp(-t / (0.12 * big))) * 0.5;
    }
    if (s->kind == SFX_KICK || s->kind == SFX_TOM) {   /* drums: a sine falling in pitch (the tom higher), a click */
        int tom = s->kind == SFX_TOM;
        if (t > 0.4) { s->kind = 0; return 0; }
        f = (tom ? 110 : 48) + (tom ? 140 : 110) * exp(-t / (tom ? 0.06 : 0.03));
        s->ph += f / RATE;
        s->ph -= floor(s->ph);
        return (sin(2 * PI * s->ph) * exp(-t / (tom ? 0.16 : 0.12)) + (t < 0.004 ? noise(&s->rnd) * 0.4 : 0)) * 0.7;
    }
    if (s->kind == SFX_SNARE) {   /* noise above about 1 kHz (the low part taken away) and a 185 Hz body */
        double x;
        if (t > 0.3) { s->kind = 0; return 0; }
        x = noise(&s->rnd);
        s->lp += 0.15 * (x - s->lp);
        s->ph += 185.0 / RATE;
        s->ph -= floor(s->ph);
        return ((x - s->lp) * exp(-t / 0.07) * 0.6 + sin(2 * PI * s->ph) * exp(-t / 0.04) * 0.4) * 0.7;
    }
    if (s->kind == SFX_MACHINE_KICK) {   /* a drum machine's: a clean sine diving from 170 to 48 Hz, a little drive */
        if (t > 0.5) { s->kind = 0; return 0; }
        f = 48 + 122 * exp(-t / 0.025);
        s->ph += f / RATE;
        s->ph -= floor(s->ph);
        return tanh(1.8 * sin(2 * PI * s->ph) * exp(-t / 0.22)) / tanh(1.8) * 0.75;
    }
    if (s->kind == SFX_MACHINE_SNARE) {   /* a drum machine's: two tuned sines and bright noise, all short */
        double x;
        if (t > 0.25) { s->kind = 0; return 0; }
        x = noise(&s->rnd);
        s->lp += 0.3 * (x - s->lp);
        s->ph += 180.0 / RATE;
        s->ph -= floor(s->ph);
        s->ph2 += 330.0 / RATE;
        s->ph2 -= floor(s->ph2);
        return ((sin(2 * PI * s->ph) * 0.6 + sin(2 * PI * s->ph2) * 0.4) * exp(-t / 0.03) * 0.5
                + (x - s->lp) * exp(-t / 0.06) * 0.6) * 0.7;
    }
    if (s->kind == SFX_HAT) {   /* a closed hi-hat: bright noise, short */
        double x;
        if (t > 0.12) { s->kind = 0; return 0; }
        x = noise(&s->rnd);
        s->lp += 0.5 * (x - s->lp);
        return (x - s->lp) * exp(-t / 0.02) * 0.45;
    }
    if (s->kind == SFX_RUMBLE) {   /* the engine: low noise, brighter for a smaller parameter */
        double rel = now > s->end ? (now - s->end) / 3500000.0 : 0;
        if (rel > 0.3) { s->kind = 0; return 0; }
        f = 180 + (128 - s->param) * 6;
        a = 1 - exp(-2 * PI * f / RATE);
        s->lp += a * (noise(&s->rnd) - s->lp);
        s->lp2 += a * (s->lp - s->lp2);
        return s->lp2 * 2.5 * exp(-rel / 0.08) * (t < 0.05 ? t / 0.05 : 1);
    }
    return 0;
}
static void voice_event(const Note *n) {
    Voice *v = &voices[n->voice];
    if (n->hz <= 0) { if (v->on && v->end > n->t) v->end = n->t; return; }   /* a rest */
    if (n->legato && v->on && v->hz == n->hz && n->t < v->end + HOLD) { v->end = n->t + n->len; return; }
    memset(v, 0, sizeof *v);
    v->hz = n->hz;
    v->start = n->t;
    v->end = n->t + n->len;
    v->on = 1;
}
static double blep(double t, double dt) {   /* polyBLEP: takes the aliasing edge off a sawtooth */
    if (t < dt) { t /= dt; return t + t - t * t - 1; }
    if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; }
    return 0;
}
static double voice_sample(Voice *v, int64_t now) {   /* now in T-states */
    static const double part[6] = { 1, 0.406, 0.240, 0.165, 0.123, 0.097 };   /* k^-1.3 */
    double age = (now - v->start) / 3500000.0, rel = now > v->end ? (now - v->end) / 3500000.0 : 0, s = 0, env;
    double tau = instrument == INSTR_PIANO ? 0.12 : 0.15;
    if (now < v->start) return 0;
    if (rel > 6 * tau) { v->on = 0; return 0; }
    env = (age < 0.004 ? age / 0.004 : 1) * exp(-rel / tau);
    if (instrument == INSTR_GUITAR) {   /* Karplus-Strong: a burst of noise round a delay line one period long */
        double x, y;
        if (!v->ks_n) {   /* pluck */
            double len = RATE / v->hz - 0.5, frac;   /* the averaging filter adds half a sample */
            static uint32_t seed = 12345;
            double prev = 0;
            if (len < 2) len = 2;
            if (len > KS_MAX - 1) len = KS_MAX - 1;
            v->ks_n = (int)len;
            frac = len - v->ks_n;
            v->ap_c = (1 - frac) / (1 + frac);   /* first-order allpass: the fraction of a sample */
            for (int i = 0; i < v->ks_n; i++) {   /* noise, a little smoothed: pick near the middle */
                double r;
                seed = seed * 1664525 + 1013904223;
                r = (seed >> 8) / 8388608.0 - 1;
                v->ks[i] = 0.5 * (r + prev);
                prev = r;
            }
        }
        x = v->ks[v->ks_pos];
        y = v->ap_c * x + v->ap_x - v->ap_c * v->ap_y;   /* tuned output */
        v->ap_x = x;
        v->ap_y = y;
        /* feedback: average with the next sample (string losses); damped fast once the note is off */
        v->ks[v->ks_pos] = 0.5 * (x + v->ks[(v->ks_pos + 1) % v->ks_n]) * (rel > 0 ? 0.9985 : 0.99999);
        v->ks_pos = (v->ks_pos + 1) % v->ks_n;
        return y * (rel > 0 ? exp(-rel / 0.08) : 1) * 0.9;
    }
    if (instrument == INSTR_PIANO) {   /* slightly stretched partials, the higher ones dying sooner */
        for (int k = 1; k <= 6; k++) {
            double f = v->hz * k * sqrt(1 + 0.0004 * k * k);
            if (f > RATE / 2) break;
            v->ph[k - 1] += 2 * PI * f / RATE;
            s += sin(v->ph[k - 1]) * part[k - 1] * exp(-age * (0.7 + 0.5 * k));
        }
        return s * env * 0.55;
    }
    for (int k = 0; k < 2; k++) {   /* synth: two sawtooths 7 cents apart through a closing low-pass */
        double dt = v->hz * (k ? 1.004 : 1.0) / RATE;
        v->ph[k] += dt;
        v->ph[k] -= floor(v->ph[k]);
        s += 2 * v->ph[k] - 1 - blep(v->ph[k], dt);
    }
    {
        double fc = 900 + 2100 * exp(-age / 0.25), a = 1 - exp(-2 * PI * fc / RATE);
        v->lp += a * (s * 0.5 - v->lp);
    }
    return v->lp * env * (0.7 + 0.3 * exp(-age / 0.3)) * 0.6;
}

/* ---- the AY-3-8912 (the user, 2026-12-13: IK+'s music, silent on a plain 48K): the 128K's sound chip at its ports, as the
 * Melodik and ZX-AY interfaces put it on a 48K, for the games with [audio] ay (game_ay). $FFFD (A15 and A14 set, A1
 * clear) picks a register and reads it, $BFFD (A15 set, A14 and A1 clear) writes it. Each write is logged with its
 * T-state and audio_mix plays the chip from them at the 128K's 1.7734 MHz (the games' note tables are for it): three
 * square waves, the noise, the envelope, the AY's 16 levels; with Stereo, A left, B in the middle, C right (ABC) */
#define AY_CLOCK 1773400.0
#define AY_GAIN 1.0        /* of MUSIC_VOLUME a channel at full level (the three at full: 21000 of 32767, no clipping): IK+ keeps
                           its channels at level 8 of 15 (0.13 of full), quiet next to the beeper games at a lower gain */
#define MAXAYE 4096
uint8_t ay_sel, ay_r[16];   /* the chip as the program sees it (in save states) */
static int64_t aye_t[MAXAYE];
static uint8_t aye_r[MAXAYE], aye_v[MAXAYE];
static int naye;
static const uint8_t ay_mask[16] = { 255, 15, 255, 15, 255, 15, 31, 255, 31, 31, 31, 255, 255, 15, 255, 255 };
static void ay_write(uint8_t v) {
    if (ay_sel > 15) return;   /* the chip answers registers 0-15 only */
    ay_r[ay_sel] = v & ay_mask[ay_sel];
    if (naye < MAXAYE) { aye_t[naye] = (int64_t)T; aye_r[naye] = ay_sel; aye_v[naye++] = ay_r[ay_sel]; }
}
/* the chip as audio_mix plays it, a frame behind: counters at its clock / 8 (a tone toggles every period, the noise
 * shifts every 2 periods, the envelope steps every 2 periods: 16 steps a cycle) */
static struct { uint8_t r[16], tout[3], nout, estep, exor, ehold, ehv; uint32_t tc[3], nc, ec, lfsr; double acc; } ay = { .lfsr = 1 };
static const double ay_dac[16] = { 0, 0.00999, 0.01445, 0.02105, 0.03070, 0.04555, 0.06450, 0.10736, 0.12659, 0.20499,
                                   0.29221, 0.37284, 0.49253, 0.63532, 0.80558, 1.0 };   /* the AY's levels (MAME's, measured) */
static void ay_set(uint8_t r, uint8_t v) {
    ay.r[r] = v;
    if (r == 13) { ay.estep = 0; ay.ec = 0; ay.ehold = 0; ay.exor = v & 4 ? 0 : 15; }   /* a new envelope starts */
}
static void ay_tick(void) {
    for (int c = 0; c < 3; c++) {
        uint32_t p = ay.r[2 * c] | (uint32_t)(ay.r[2 * c + 1] & 15) << 8;
        if (++ay.tc[c] >= (p ? p : 1)) { ay.tc[c] = 0; ay.tout[c] ^= 1; }
    }
    uint32_t np = ay.r[6] & 31, ep = ay.r[11] | (uint32_t)ay.r[12] << 8;
    if (++ay.nc >= 2 * (np ? np : 1)) {
        ay.nc = 0;
        ay.lfsr = (ay.lfsr >> 1) | (((ay.lfsr ^ (ay.lfsr >> 3)) & 1) << 16);
        ay.nout = (uint8_t)(ay.lfsr & 1);
    }
    if (++ay.ec >= 2 * (ep ? ep : 1)) {
        ay.ec = 0;
        if (!ay.ehold && ++ay.estep > 15) {   /* the cycle's end: shape bits continue, attack, alternate, hold */
            uint8_t sh = ay.r[13];
            if (!(sh & 8)) { ay.ehold = 1; ay.ehv = 0; }
            else if (sh & 1) { ay.ehold = 1; ay.ehv = (uint8_t)(15 ^ ay.exor ^ (sh & 2 ? 15 : 0)); }
            else { if (sh & 2) ay.exor ^= 15; ay.estep = 0; }
        }
    }
}
static void ay_sample(double *ch) {   /* the three channels' levels over one sample, averaged over its ticks */
    double sum[3] = { 0, 0, 0 };
    int n = 0;
    for (ay.acc += AY_CLOCK / 8 / RATE; ay.acc >= 1; ay.acc -= 1, n++) {
        ay_tick();
        for (int c = 0; c < 3; c++) {
            uint8_t a = ay.r[8 + c], v = a & 16 ? (ay.ehold ? ay.ehv : (uint8_t)(ay.estep ^ ay.exor)) : a & 15;
            if ((ay.tout[c] | (ay.r[7] >> c & 1)) & (ay.nout | (ay.r[7] >> (c + 3) & 1))) sum[c] += ay_dac[v];
        }
    }
    for (int c = 0; c < 3; c++) ch[c] = n ? sum[c] / n : 0;
}

/* ---- ports ---- */
uint8_t io_in(uint16_t port) {
    uint8_t v = 0x1F;
    if (rzx_on) {
        if (rzx_in < rzx_in_end) return rzx_data[rzx_in++];
        fprintf(stderr, "rzx: frame %u reads more ports than the recording: out of step with it\n", rzx_frame);
        exit(1);
    }
    if (game_ay && (port & 0xC002) == 0xC000) return ay_sel < 16 ? ay_r[ay_sel] : 0xFF;   /* the AY's register */
    if (reads_data && !(port & 1)) {   /* rzx_keys.py's reads in order: the next one for this half-row */
        if (reads_log && port == 0xFEFE) {   /* --reads-log FILE: at each scan's start, where in the reads and the 48 bytes
                                                at $A2C0 (Head over Heels' two characters: compared with rzxplay's) */
            uint32_t k = (uint32_t)reads_pos;
            fwrite(&k, 4, 1, reads_log); fwrite(mem + 0xA2C0, 1, 48, reads_log);
        }
        if (sync_data && port == 0xFEFE) {   /* --reads-sync: the recorded scan nearest here whose state is ours */
            long best = -1;
            static long sync_j;   /* where the last search began: the reads go on forward */
            while (sync_j > 0 && SYNC_READ(sync_j) >= reads_pos - 60) sync_j--;
            while (sync_j < sync_n && SYNC_READ(sync_j) < reads_pos - 60) sync_j++;
            for (long j = sync_j; j < sync_n; j++) {
                const uint8_t *e = sync_data + SYNC_HEAD + j * (4 + sync_len) + 4;
                long k = SYNC_READ(j);
                if (k > reads_pos + 60) break;
                int same = 1;
                for (long b = 0; b < sync_len && same; b++) same = e[b] == mem[sync_data[2 + b * 2] | sync_data[3 + b * 2] << 8];
                if (same && (best < 0 || labs(k - reads_pos) < labs(best - reads_pos))) best = k;
            }
            /* forward only: going back re-reads scans from before a key went down, a release that never was (Head
               over Heels' swap key, O, held over the game's start, toggled twice) */
            if (best > reads_pos) { reads_pos = best; reads_synced++; }
        }
        if (reads_shift && port == 0xFEFE && reads_pos >= reads_shift_at) {   /* --reads-at K D: once (the two machines' */
            reads_pos += reads_shift;                                          /* games start a scan apart) */
            reads_shift = 0;
        }
        if (reads_pos < reads_n && READ_PORT(reads_pos) == port) return reads_data[reads_pos++ * 7 + 2];
        /* Head over Heels' $BFFE after a scan is not there each time on either machine (on the 128K's longer, music-laden
           frames it moves): one we read that the recording has not is "no key", one it has that we do not read is passed */
        if (port == 0xBFFE) return 0xBF;
        if (reads_pos + 1 < reads_n && READ_PORT(reads_pos) == 0xBFFE && READ_PORT(reads_pos + 1) == port) {
            reads_pos += 2;
            return reads_data[(reads_pos - 1) * 7 + 2];
        }
        for (long k = reads_pos + 1; k < reads_n && k < reads_pos + 16; k++)   /* out of step: on to the next one */
            if (READ_PORT(k) == port) {
                if (reads_miss++ < 30) fprintf(stderr, "reads: %ld skipped at frame %u for port %04x\n", k - reads_pos, frame_no, port);
                reads_pos = k + 1;
                return reads_data[k * 7 + 2];
            }
        if (reads_pos < reads_n) {
            if (reads_miss++ < 30) fprintf(stderr, "reads: none for port %04x at frame %u (read %ld)\n", port, frame_no, reads_pos);
            return 0xFF;
        }
    }
    if ((uint8_t)port == 0x1F && game_kempston) return kempston;   /* 000FUDLR */
    if (port & 1) return 0xFF;
    for (int r = 0; r < 8; r++)
        if (!(port & (0x100 << r))) { v &= keyrow[r]; rows_read |= (uint8_t)(1 << r); }
    return v | 0xE0;
}
/* ---- the border through the frame (the user, 2026-12-13: as a real Spectrum's): each change of its colour with its
 * T-state, as SkoolKit's rzxplay logs it (the OUT's T-state + 1, in steps of 4); at a frame's end border_map() makes the
 * frame's colour for every 4 T-states of each line (bmap: from x 0, 20 T-states before the frame's first T-state, as
 * SkoolKit's screen.py draws it; the screen's first line is line 64, its first pixel at x 24), which render() draws */
#define MAXB 4096
static int64_t bev_t[MAXB];
static uint8_t bev_c[MAXB], bev_c0;   /* bev_c0: the colour at the log's start */
static int nbev;
static uint8_t bmap[312][56];
static void border_map(void) {   /* frame_end: the frame that ended */
    int64_t f0 = rzx_on ? (int64_t)rzx_f0 : (int64_t)next_int - 2 * FRAME_T, f1 = rzx_on ? (int64_t)rzx_t0 : f0 + FRAME_T;
    int e = 0, k = 0;
    uint8_t c = bev_c0;
    for (int b = 0; b < 312 * 56; b++) {
        while (e < nbev && (bev_t[e] - f0 < 0 ? 0 : ((bev_t[e] - f0) >> 2) + 5) <= b) c = bev_c[e++];
        bmap[b / 56][b % 56] = c;
    }
    while (k < nbev && bev_t[k] < f1) bev_c0 = bev_c[k++];   /* the next frame's changes stay */
    memmove(bev_t, bev_t + k, (nbev - k) * sizeof *bev_t);
    memmove(bev_c, bev_c + k, (nbev - k) * sizeof *bev_c);
    nbev -= k;
}
/* [bank]: OUT $7FFD (A15 and A1 clear, the 128K's paging) with the game's bank swaps its 16K in at $C000, another
 * swaps it out (the 48K's memory back): the bank's code runs from dispatch's K_ labels while bank_in */
uint8_t bank_in;
static uint8_t bank_other[0x4000];   /* the 16K not paged in: the bank's, or the 48K's $C000-$FFFF while the bank is in */
static void bank_swap(void) {
    static uint8_t t[0x4000];
    memcpy(t, mem + 0xC000, sizeof t);
    memcpy(mem + 0xC000, bank_other, sizeof t);
    memcpy(bank_other, t, sizeof t);
}
uint8_t mem48(uint16_t a) {   /* the 48K's byte at a, also while the bank is in (game.toml's expressions: the Dizzy games'
    room, which their AY tune's bank hides for the whole tune) */
    return bank_in && a >= 0xC000 ? bank_other[a - 0xC000] : mem[a];
}
static void bank_page(uint8_t v) {
    uint8_t in = (v & 7) == game_bank_page;
    if (in != bank_in) { bank_swap(); bank_in = in; }
}
static void music_apply(void) {   /* the game's 128K flag as the Music option says; off: the AY silent */
    if (!game_bank_len) {   /* built from a snapshot, the bank's music not in it: the 48K's way always */
        if (game_bank_flag) mem[game_bank_flag] = 0;
        return;
    }
    mem[game_bank_flag] = (uint8_t)ay_music;
    if (!ay_music) {
        uint8_t sel = ay_sel;
        for (ay_sel = 8; ay_sel <= 10; ay_sel++) ay_write(0);   /* the three channels' levels */
        ay_sel = sel;
    }
}
static void bank_reset(void) {   /* the start: the 48K's memory in, the bank's bytes beside it */
    bank_in = 0;
    memset(bank_other, 0, sizeof bank_other);
    memcpy(bank_other, game_bank_data, game_bank_len);
    music_apply();
}
void io_out(uint16_t port, uint8_t v) {
    uint8_t s = (v >> 4) & 1;
    if (game_ay && (port & 0xC002) == 0xC000) ay_sel = v;   /* the AY's register */
    else if (game_ay && (port & 0xC002) == 0x8000) ay_write(v);
    if (game_bank_len && !(port & 0x8002)) bank_page(v);
    if (port & 1) return;
    if ((v & 7) != border && nbev < MAXB) { bev_t[nbev] = (int64_t)T + 1; bev_c[nbev++] = v & 7; }
    border = v & 7;
    if ((audio_mute || audio_muting) && instrument) return;   /* played on the instrument instead */
    if (s != speaker && nev < MAXEV) {
        if ((int64_t)T - edge_t > PAN_GAP && pan_t < edge_t) pan_cur = 0;   /* a new sound with no pan of its own */
        edge_t = (int64_t)T;
        ev_t[nev] = (int64_t)T;
        ev_p[nev] = (float)pan_cur;
        ev_v[nev++] = s;
    }
    speaker = s;
}

/* ---- colour clash fix (F3, for games with [clash] in game.toml) ----
 * The game's memory is untouched: a colour per pixel is kept here and used only to draw.
 * game.toml [clash] marks instructions (clash_mode while they run):
 *   sprite_colour  attribute writes that colour just the pixels drawn since the previous
 *                  sprite was coloured (the sprite itself)
 *   sprite_draw    pixels they turn on take clash_ink, set by [clash.ink]
 *   sprite_xor     sprites drawn with XOR: each pixel keeps the XOR of the ids ([clash] sprite_id,
 *                  clash_id) of the sprites that flipped it, on or off, and shows the colour its id
 *                  last drew with: overlapping sprites part with their own colours, even when one
 *                  changes colour between drawing and erasing itself; with no id left a pixel is
 *                  as before (px_base), and attribute writes leave it alone while it has one
 *   ignore        attribute writes left out (the game's own sprite colouring)
 *   scroll        the screen copied onto itself (LDIR, LDDR): the pixels keep their colours
 * Every other attribute write colours its whole cell, as on the Spectrum, and makes its
 * pixels background: those keep their colour when they reappear where a sprite was. */
enum { PX_KNOWN = 0x10, PX_BG = 0x20, PX_PUNCHED = 0x40, PX_BLIT = 0x80 };   /* low 4 bits: colour 0-15 */
#define PX_COVER (PX_BG | PX_PUNCHED)   /* a clear pixel of a copied sprite: paper that hides the [backgrounds] picture */
#define PX_PAINT (PX_BLIT | PX_PUNCHED)   /* a clear pixel shown in its own colour ([clash.cells]); with PX_BG as paper */
uint8_t clash_mode, clash_ink, clash_buffer, clash_bits, clash_cover, clash_id, clash_keep, clash_erase;
const uint8_t *clash_dots;   /* z80.h clash_tiles */
uint16_t clash_src;
static uint8_t px_id[192 * 256], id_ink[256];   /* sprite_xor: XOR of the ids per pixel; each id's colour */
static uint8_t px_cov[192 * 256];   /* [clash] solid: XOR of the ids whose cover (silhouette) holds each pixel */
static uint8_t px_base[192 * 256];   /* sprite_xor: the pixel as it was before sprites flipped it (px_id 0) */
int bg_phase;   /* [backgrounds] on / off: phase (default 1) after an on instruction, 0 after an off one */
/* Games that build each frame in a buffer from a copy of the screen without sprites (Manic
 * Miner) name that copy in [clash] buffer, and the instructions after which the screen shows
 * it (buffer_on, buffer_off). [clash.sprite_bits] instructions write sprites into the frame
 * buffer: their bits are marked here per pixel, with the sprite's colour ([clash.ink]) or
 * SPR_CELL (the cell's). On the screen a sprite pixel has its sprite's colour, so a sprite
 * stays in front; another set pixel that is set in the copy too is background and takes the
 * copy's ink; the rest keep the cell's ink.
 * Games that draw everything into a frame buffer of their own layout and copy parts of it to
 * the screen (Alien 8) mark the sprites the same way ([clash.sprite_bits], buffer[3] is the
 * frame buffer) and name the copying instructions in [clash] blit (mode 5): a pixel copied
 * from the frame buffer takes the colour its sprite left there (PX_BLIT: the cell's attribute
 * writes leave it alone). */
enum { SPR_COLOUR = 0x10, SPR_CELL = 0x20, SPR_COVER = 0x40 };   /* low 4 bits: colour 0-15; COVER: under a sprite, clear */
static uint8_t tint_old[65536], tint_new[65536], tint_on[65536];
static uint8_t cell_bg[768], cell_bg_on[768];   /* the colour the last tint_copy gave each cell's background */   /* [clash] tint: an attribute buffer's cells before a sprite's colour */
static uint8_t spr_work[6144 * 8], spr_shown[6144 * 8];   /* per pixel of the frame buffer / on the screen */
void clash_buffer_clear(void) { memset(spr_work, 0, sizeof spr_work); }
/* [clash.masked]: n bytes of a sprite at a, about to lose the pixels the scenery hides (Monty on the Run cuts Monty where a
   platform is): kept whole, for solid. In spr_work, which such a game has no use for: so a save state holds them */
void clash_unmasked(uint16_t a, int n) { while (n--) { spr_work[a & 0x7FFF] = mem[a]; spr_work[0x8000 | (a & 0x3FFF)] = 0; a++; } }
void clash_thin(uint16_t a, uint8_t m) { spr_work[a & 0x7FFF] &= m; spr_work[0x8000 | (a & 0x3FFF)] = 1; }   /* the game thins it out: he dissolves when he dies */
int clash_thinned(uint16_t a) { return game_clash_masked && spr_work[0x8000 | (a & 0x3FFF)]; }   /* only dots left: no inside */
/* and where the game wipes a cell such a sprite is on (a coin Monty takes), its marks go there and then: the sprite's own erase,
   soon after, must not put them back (else a few of its pixels stay behind). Per pixel, its id (0: px_id, 1: px_cov) and when */
static uint8_t gone_id[2][192 * 256];
static unsigned gone_at[2][192 * 256];
static void clash_gone(int k, int p, uint8_t id) { if (game_clash_masked && id) { gone_id[k][p] = id; gone_at[k][p] = frame_no; } }
void clash_new_room(void) { memset(gone_id, 0, sizeof gone_id); }   /* its sprites are not erased, only wiped: nothing to wait for */
static int clash_was_gone(int k, int p) {   /* half a second at most */
    if (!clash_erase || gone_id[k][p] != clash_id) return 0;
    gone_id[k][p] = 0;
    return frame_no - gone_at[k][p] < 25;
}
uint8_t clash_byte(uint16_t a) { return game_clash_masked ? mem[a] | spr_work[a & 0x7FFF] : mem[a]; }
void clash_buffer_shown(void) { memcpy(spr_shown, spr_work, sizeof spr_shown); }
static int clash_on, in_colour, paused, start_full;   /* starts with the original colours, in a window */
static uint8_t px[192 * 256], cell_paper[768];
static uint8_t cell_ink[768];   /* the ink each cell's last attribute write the fix saw gave it (0x80: known); [clash] keep_bg */
static uint32_t px_batch[192 * 256], batch = 1, colour_batch;   /* batch a pixel was drawn in; 0 = coloured */

static uint8_t ink_of(uint8_t at) { return (uint8_t)((at & 7) | ((at >> 3) & 8)); }
static int cover_skipped(int p)   /* pixel p (y * 256 + x) in [clash] cover_skip */
{
    const int *k = game_clash_cover_skip;
    int x = p & 255, y = p >> 8;
    return k[2] > 0 && x >= k[0] && x < k[0] + k[2] && y >= k[1] && y < k[1] + k[3];
}
static uint16_t row_addr(int y, int col) {
    return (uint16_t)(0x4000 | ((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2) | col);
}
static void colour_cell(int c, uint8_t at) {
    int y0 = (c >> 5) * 8, col = c & 31;
    /* [clash] repaint: a cell given another paper is something else now (Mikie's high scores printed over a
       teacher): the pixels a sprite left lit take its ink */
    int keep = !game_clash_repaint || cell_paper[c] == ((at >> 3) & 15);
    cell_paper[c] = (at >> 3) & 15;
    cell_ink[c] = (uint8_t)(0x80 | ink_of(at));
    for (int y = y0; y < y0 + 8; y++) {
        uint8_t bits = mem[row_addr(y, col)];
        for (int i = 0; i < 8; i++) {
            int p = y * 256 + col * 8 + i;
            if (px_id[p]) {   /* a sprite_xor sprite's pixel, or a background one it turned off: its own; the lit
                                 pixel under it is background, coloured with the rest (Treasure Island Dizzy draws a
                                 room on black cells, then colours them: the sea's waves came back black) */
                if ((px_base[p] & PX_KNOWN) && !((px_base[p] & PX_BLIT) && keep)) {
                    uint8_t nb = (uint8_t)(PX_KNOWN | PX_BG | ink_of(at));
                    if (px[p] == px_base[p]) px[p] = nb;
                    px_base[p] = nb;
                }
                continue;
            }
            px[p] = !(bits & (0x80 >> i)) ? (px[p] == PX_COVER ? PX_COVER : 0)   /* cleared pixels forget, but for a sprite's */
                  : (px[p] & PX_BLIT) && keep ? px[p] : (uint8_t)(PX_KNOWN | PX_BG | ink_of(at));
            px_batch[p] = 0;
        }
    }
}
static void report_write(uint16_t a, uint8_t v) {
    uint32_t *r = report[cur_pc];
    if (a < 0x5800) {
        uint8_t set = (uint8_t)(v & ~mem[a]);
        int y = ((a >> 5) & 0xC0) | ((a >> 8) & 7) | ((a >> 2) & 0x38);
        r[0]++;
        for (; set; set &= set - 1) r[1]++;
        if (v & ~mem[a]) drawn[(y >> 3) * 32 + (a & 31)] = 1;
    } else {
        r[2]++;
        if (drawn[a - 0x5800]) r[3]++;
        drawn[a - 0x5800] = 0;
    }
}
void screen_write(uint16_t a, uint8_t v) {
    if (clash_mode == 4 || clash_mode == 13) {   /* a sprite into the frame buffer ([clash.sprite_bits]) */
        uint16_t o = (uint16_t)(a - game_clash_buffer[3]);
        uint8_t mark = clash_ink == 0xFF ? SPR_CELL : (uint8_t)(SPR_COLOUR | ink_of(clash_ink));
        if (o < sizeof spr_work / 8)
            for (int i = 0; i < 8; i++)
                if (clash_bits & (0x80 >> i)) spr_work[o * 8 + i] = mark;
                else if (clash_cover & (0x80 >> i)) spr_work[o * 8 + i] = SPR_COVER;
                else if (clash_mode == 13) spr_work[o * 8 + i] = 0;   /* [clash] replace: the whole byte drawn anew
                    (Bruce Lee's tiles back under a character): its old marks go, else a cover left a black trail */
        return;
    }
    if (clash_mode == 10) {   /* [clash] tint: a sprite's colour given to a cell of an attribute buffer: its colour
                                 before and after, for tint_copy */
        tint_old[a] = mem[a]; tint_new[a] = v; tint_on[a] = 1;
        return;
    }
    if (clash_mode == 6) {   /* the game clears part of the frame buffer ([clash] erase): its marks go */
        uint16_t o = (uint16_t)(a - game_clash_buffer[3]);
        if (o < sizeof spr_work / 8) memset(spr_work + o * 8, 0, 8);
        return;
    }
    if (report) { report_write(a, v); return; }
    /* test runs keep no colours (faster), but those that shoot frames or save a state: its colours go in it (a slot saved
       without them showed Sabre Wulf's plants black with the fix on, until the next screen) */
    if ((test_frames && !shot_frame && !shot_every && !save_at) || !game_clash) return;
    if (a < 0x5800) {
        int y = ((a >> 5) & 0xC0) | ((a >> 8) & 7) | ((a >> 2) & 0x38), p = y * 256 + (a & 31) * 8;
        int c = (y >> 3) * 32 + (a & 31);
        if (clash_mode == 12) {   /* [clash] redraw: a store that draws the whole byte anew (Saboteur II's picture after a
                                     mission): what its pixels were forgotten, then as any write (else pixels lit before
                                     and after kept the colours of the screen before) */
            for (int i = 0; i < 8; i++) { clash_gone(0, p + i, px_id[p + i]); clash_gone(1, p + i, px_cov[p + i]); }
            memset(px + p, 0, 8); memset(px_id + p, 0, 8); memset(px_cov + p, 0, 8); memset(px_batch + p, 0, 8 * sizeof *px_batch);
            clash_mode = 0;
        }
        if (clash_mode == 9) {   /* sprite_draw with [clash.sprite_bits] (Mikie, which ORs its background back over
            the sprites): the sprite's own pixels take its ink where the background is lit too, so it stays in
            front; the rest of its cover forgets (the background's colour); clash_ink 0xFF (or other paper): all */
            int own = clash_ink != 0xFF && ((clash_ink >> 3) & 7) == (cell_paper[c] & 7);
            for (int i = 0; i < 8; i++, p++)
                if (clash_cover & (0x80 >> i)) {
                    px[p] = own && (clash_bits & v & (0x80 >> i)) ? (uint8_t)(PX_KNOWN | PX_BLIT | ink_of(clash_dots ? clash_dots[i] : clash_ink)) : 0;
                    px_batch[p] = 0;
                }
            clash_dots = NULL;
            return;
        }
        if (clash_mode == 8) {   /* scroll: the screen copied onto itself (clash_src), its pixels' colours with it */
            uint16_t s = clash_src;
            if (s >= 0x4000 && s < 0x5800) {
                int q = ((((s >> 5) & 0xC0) | ((s >> 8) & 7) | ((s >> 2) & 0x38)) * 256) + (s & 31) * 8;
                memmove(px + p, px + q, 8); memmove(px_id + p, px_id + q, 8); memmove(px_base + p, px_base + q, 8); memmove(px_cov + p, px_cov + q, 8);
                memset(px_batch + p, 0, 8 * sizeof *px_batch);
            }
            return;
        }
        if (clash_mode == 5) {   /* blit: from the frame buffer at clash_src (HL for LDIR), with its pixels' colours */
            uint16_t o = (uint16_t)(clash_src - game_clash_buffer[3]);
            for (int i = 0; i < 8; i++, p++) {
                uint8_t s = o < sizeof spr_work / 8 && (v & (0x80 >> i)) ? spr_work[o * 8 + i] : 0;
                px[p] = (s & SPR_COLOUR) ? (uint8_t)(PX_KNOWN | PX_BLIT | (s & 15))
                      : !(v & (0x80 >> i)) && o < sizeof spr_work / 8 && (spr_work[o * 8 + i] & SPR_COVER) && !cover_skipped(p) ? PX_COVER
                      : (v & (0x80 >> i)) && cell_bg_on[c] ? (uint8_t)(PX_KNOWN | PX_BG | ink_of(cell_bg[c])) : 0;
                px_batch[p] = 0;
            }
            return;
        }
        uint8_t set = (uint8_t)(v & ~mem[a]);
        /* sprite_draw: the sprite's ink where the cell has the sprite's paper; on other paper
         * (sky, panels) the game's own colours stay; clash_ink 0xFF: the cell's colour too */
        uint8_t ink = ink_of((clash_mode == 2 || clash_mode == 7) && clash_ink != 0xFF && ((clash_ink >> 3) & 7) == (cell_paper[c] & 7) ? clash_ink : mem[0x5800 + c]);
        uint8_t clr = (uint8_t)(mem[a] & ~v);
        in_colour = 0;   /* drawing again: the next sprite colour write starts a new batch */
        /* sprite_xor; with [clash] solid, id 0 is a sprite with no colour of its own: drawn as an unlisted one,
           but the ids of the sprites it crosses kept (else those were left behind when they erased themselves) */
        if (clash_mode == 7 && (clash_id || !game_clash_solid)) {
            uint8_t flip = game_clash_masked ? clash_bits : (uint8_t)(mem[a] ^ v);   /* masked: with the pixels the game leaves out */
            if (game_clash_solid || game_clash_front)   /* drawn and erased with the same cover: it comes and goes with the sprite */
                for (int i = 0; i < 8; i++)
                    if ((clash_cover & (0x80 >> i)) && !cover_skipped(p + i) && !clash_was_gone(1, p + i)) px_cov[p + i] ^= clash_id;
            id_ink[clash_id] = game_clash_solid && clash_ink != 0xFF ? ink_of(clash_ink) : ink;   /* solid: whole in its own colour, whatever cell came last */
            for (int i = 0; i < 8; i++, p++)
                if ((flip & (0x80 >> i)) && !clash_was_gone(0, p)) {
                    if (!px_id[p])   /* an unlit pixel is no background (but a sprite's paper) */
                        px_base[p] = !(mem[a] & (0x80 >> i)) && (px[p] & PX_BG) && px[p] != PX_COVER ? 0 : px[p];
                    px_id[p] ^= clash_id;   /* back to none: as before; background keeps its colour */
                    px[p] = !px_id[p] || (px_base[p] & PX_BG) ? px_base[p] : (uint8_t)(PX_KNOWN | id_ink[px_id[p]]);
                    px_batch[p] = 0;
                }
            return;
        }
        for (int i = 0; i < 8; i++, p++) {
            /* a sprite drawn with XOR turns off another sprite's pixels and turns them on again
             * when it erases itself: those keep their own colour */
            if (clash_mode == 2 && (clr & (0x80 >> i)) && (px[p] & (PX_KNOWN | PX_BG)) == PX_KNOWN && (px[p] & 15) != ink)
                px[p] |= PX_PUNCHED;
            if (!clash_mode && ((clr & (0x80 >> i)) || !v) && (px_id[p] || (px[p] & (PX_KNOWN | PX_BG)) == PX_KNOWN)) {
                clash_gone(0, p, px_id[p]);
                px[p] = px_id[p] = 0;   /* a sprite's pixel wiped by something else (or its byte cleared): forgotten */
            }
            if (!clash_mode && !v) { clash_gone(1, p, px_cov[p]); px_cov[p] = 0; }   /* (clash_mode 7 here: a solid game's id 0, which keeps both) */
            /* sprite_draw lighting a pixel marked lit background: a stale mark (the game cleared it
               without the fix seeing it, Pssst's flower at the end of a round): the sprite's now */
            if (!(set & (0x80 >> i)) || ((px[p] & PX_BG) && !(clash_mode == 2 && (px[p] & PX_KNOWN)))) continue;
            if (clash_mode == 2 && (px[p] & PX_PUNCHED)) { px[p] &= ~PX_PUNCHED; continue; }
            /* sprite_draw pixels already have their colour; one of their own (not the cell's, 0xFF)
               stays when the game then colours the cell for something else (Pssst's shelf under a can) */
            px[p] = (uint8_t)(PX_KNOWN | ink | (clash_mode == 2 && clash_ink != 0xFF ? PX_BLIT : 0));
            px_batch[p] = clash_mode == 2 ? 0 : batch;
        }
    } else if (clash_mode == 11) {   /* [clash] tint_copy: a tinted cell copied from the buffer (clash_src) shows its
                                        background in the ink it had before; its sprites' pixels keep their own */
        uint16_t s = clash_src;   /* still the tinted value (a cell the game leaves tinted is not tinted again) */
        if (tint_on[s] && v != tint_new[s]) tint_on[s] = 0;   /* something else since: the game's colour */
        uint8_t at = tint_on[s] ? (uint8_t)((v & 0xF8) | (tint_old[s] & 7)) : v;
        colour_cell(a - 0x5800, at);
        cell_bg[a - 0x5800] = at; cell_bg_on[a - 0x5800] = 1;   /* for the next blit of its pixels */
    } else if (clash_mode == 3) {   /* ignore: the ink replaced by the per-pixel colours; the paper is the cell's still
                                       (Lunar Jetman's $8767 puts a cell's black paper back after another painted it red) */
        cell_paper[a - 0x5800] = (v >> 3) & 15;
    } else if (clash_mode == 8) {   /* scroll: the attributes copied too, the cell's paper with them */
        if (clash_src >= 0x5800 && clash_src < 0x5B00) cell_paper[a - 0x5800] = cell_paper[clash_src - 0x5800];
    } else if (clash_mode == 1) {
        int c = a - 0x5800, y0 = (c >> 5) * 8, x0 = (c & 31) * 8;
        if (!in_colour) { colour_batch = batch++; in_colour = 1; }
        for (int y = y0; y < y0 + 8; y++)
            for (int p = y * 256 + x0; p < y * 256 + x0 + 8; p++)
                if (px_batch[p] == colour_batch) { px[p] = (uint8_t)(PX_KNOWN | ink_of(v)); px_batch[p] = 0; }
    } else {
        colour_cell(a - 0x5800, v);
    }
}

/* [clash.cells] (The Trap Door): the screen is drawn from a map of tiles, one tile per cell
 * (game_cells: two maps of 32 x 20 cells, 3 bytes each: tile set, tile, attribute). A tile
 * written over another keeps the one under it here; where the game then took that one's ink
 * for the new cell's paper (a sprite over a striped floor shows a solid block), the fix shows
 * the tile under it instead, its ink where it has pixels, its paper elsewhere. */
static uint8_t cell_under[2][640][3];   /* tile set (0: none), tile, attribute */
void cells_write(uint16_t a, uint8_t set) {   /* the game is about to write a tile set at a */
    (void)set;
    for (int m = 0; m < 2; m++) {
        unsigned o = (uint16_t)(a - game_cells[m]);
        if (o < 640 * 3 && o % 3 == 0)
            memcpy(cell_under[m][o / 3], mem + a, 3);   /* what is there now (set 0 after the clear: none) */
    }
}
void cells_draw(uint16_t scr, uint16_t att, uint8_t v) {   /* byte v of a cell's tile about to go to scr */
    int c = att - 0x5800, m = game_cells_current() & 1;
    int y = ((scr >> 5) & 0xC0) | ((scr >> 8) & 7) | ((scr >> 2) & 0x38), p = y * 256 + (scr & 31) * 8;
    for (int i = 0; i < 8; i++)
        if ((px[p + i] & (PX_PAINT | PX_KNOWN)) == PX_PAINT) px[p + i] = 0;   /* this cell's last painting */
    if (c < 0 || c >= 640 || !cell_under[m][c][0])
        return;
    const uint8_t *u = cell_under[m][c];
    uint8_t ink = u[2] & 7, pap = (u[2] >> 3) & 7, top = mem[(uint16_t)(game_cells[m] + c * 3 + 2)];
    if (!(u[2] & 0x40) || ((top >> 3) & 7) != ink || ink == pap)
        return;   /* the game kept the paper: nothing borrowed */
    uint8_t b = mem[(uint16_t)(mem[(uint16_t)(game_cells_sets + 2 * u[0])] + 256 * mem[(uint16_t)(game_cells_sets + 2 * u[0] + 1)]
                               + 8 * u[1] + (y & 7))];
    if (u[2] & 0x80) {   /* drawn mirrored */
        uint8_t r = 0;
        for (int i = 0; i < 8; i++) r |= ((b >> i) & 1) << (7 - i);
        b = r;
    }
    for (int i = 0; i < 8; i++)   /* the cells are bright (the game sets bit 6 of each attribute) */
        if (!(v & (0x80 >> i)))
            px[p + i] = (b & (0x80 >> i)) ? (uint8_t)(PX_PAINT | (ink + 8)) : (uint8_t)(PX_PAINT | PX_BG | (pap + 8));
}

/* ---- backgrounds (F4, for games with [backgrounds] in game.toml) ----
 * the game's .zxbg next to the exe ("Alien 8.zxbg"; older builds: backgrounds.zxbg), every picture of the game in one file (recomp.py's
 * pack_backgrounds: "ZXBG", u16 version 1, u16 count, a u32 offset per picture, QOI images);
 * game_background() (from game.toml) picks one each frame, -1 none. Inside game_bg_paper (screen pixels: the border lies outside 0-255 x 0-191),
 * paper and border pixels of the game_bg_transparent() colours show it (ink too with game_bg_ink); with
 * game_bg_border, so does every border pixel of game_bg_area, the picture's window (the paper
 * part made to reach the frame's edges). A picture counts as game_bg_size Spectrum
 * pixels; game_bg_scroll() gives the top left corner of the part shown (x wraps around, y stops
 * at the edges) and the picture glides there (parallax). It is drawn at the image's resolution
 * under GLSL shaders (Pixel), at the Spectrum's under slang presets and GDI. */
typedef struct { uint32_t *img, *small; uint8_t *sky; int w, h; } Background;   /* small: game_bg_size pixels; sky, as many: 1 where a cut-out shows it (NULL: no cut-out) */
#define MAXBG 96   /* Jet Set Willy: a picture for each of its 61 rooms and its themes */
static Background bgs[MAXBG];
static int bg_on, bg_last = -1;
static float bg_x, bg_y;
static float bg_turn, bg_cx, bg_cy;   /* move_at (Elite): the picture's angle, and its point at the area's centre */
void bg_move(double turn, double dx, double dy) {   /* the game's own motion, one step: the content turns round the
                                                       area's centre and slides dx, dy on the screen */
    float c = (float)cos(bg_turn), sn = (float)sin(bg_turn);
    bg_cx -= (float)(c * dx - sn * dy);
    bg_cy -= (float)(sn * dx + c * dy);
    bg_turn += (float)turn;
    if (bg_turn > 6.2831853f) bg_turn -= 6.2831853f; else if (bg_turn < 0) bg_turn += 6.2831853f;
}
static VideoBackground bg_view;   /* for video.c; img NULL: none */

/* ---- [[backgrounds.disc]]: planets and suns behind the game's own circles (Elite; the user, 2026-12-16: a picture for
 * each planet). Made here, not drawn by hand: kind (PLANETS below; 32 and over a star) and seed give always the same one.
 * A picture is made while the game runs: 64 pixels at once, then 256 and 1024, a few rows a frame. Light from above on
 * the left: the picture turns with the sky */
#define DISC_SIZE 1024      /* the largest picture, pixels; its halves down to 32 follow */
#define DISC_LEVELS 6
#define DISCS 2             /* at once: a planet and its sun */
#define DISC_PLANET 0.94f   /* the circle's part of the picture: round it the air of a planet, the glow of a star */
#define DISC_STAR 0.5f
#define DISC_LIGHT 100.0f   /* a planet's lighter parts come just over this, of 255 (the letters: 215) */
#define DISC_LIGHTS 16      /* kind: + 16, cities on the night side (none on gas) */
typedef struct {
    uint8_t ramp[5][3];     /* colours from the lowest ground to the highest, at at[] (256ths) */
    uint8_t at[5];
    float freq, warp;       /* size of the lands; how far they are twisted */
    uint8_t cloud[3], air[3];
    float clouds, bands, caps, glow;   /* clouds 0-1; bands of a gas giant; ice at the poles; light of its own in the low parts */
} PlanetKind;
static const PlanetKind planets[] = {
    /* ocean   */ { { {6,20,62}, {16,66,128}, {186,170,112}, {54,108,44}, {150,134,104} }, { 0, 126, 134, 146, 205 }, 1.5f, .7f, {250,250,252}, {96,150,235}, .62f, 0, .80f, 0 },
    /* jungle  */ { { {8,38,52}, {20,86,92}, {60,112,40}, {26,82,28}, {118,128,58} }, { 0, 92, 104, 150, 215 }, 1.9f, .9f, {236,246,236}, {110,190,150}, .50f, 0, .95f, 0 },
    /* desert  */ { { {92,44,24}, {158,84,42}, {206,138,76}, {226,178,118}, {246,222,180} }, { 0, 88, 130, 170, 225 }, 1.7f, 1.2f, {238,208,168}, {220,150,100}, .16f, 0, .90f, 0 },
    /* rock    */ { { {46,44,46}, {84,80,80}, {118,112,108}, {150,144,138}, {196,190,182} }, { 0, 90, 130, 170, 225 }, 2.6f, .5f, {200,200,200}, {120,120,130}, 0, 0, 2, 0 },
    /* gas     */ { { {112,62,42}, {186,124,80}, {232,206,166}, {164,98,64}, {246,230,202} }, { 20, 92, 128, 166, 235 }, 1.0f, 1.0f, {255,255,255}, {200,160,120}, 0, 5.0f, 2, 0 },
    /* gas, blue */ { { {22,48,104}, {46,100,160}, {140,190,214}, {60,124,176}, {222,238,244} }, { 20, 92, 130, 168, 235 }, 1.0f, .9f, {255,255,255}, {120,180,230}, 0, 4.0f, 2, 0 },
    /* ice     */ { { {58,98,140}, {112,158,196}, {176,206,226}, {220,234,244}, {255,255,255} }, { 0, 84, 124, 164, 220 }, 2.1f, 1.3f, {255,255,255}, {170,210,245}, .35f, 0, .72f, 0 },
    /* lava    */ { { {255,196,72}, {232,84,20}, {64,28,24}, {44,36,36}, {92,80,76} }, { 60, 88, 104, 140, 220 }, 2.2f, 1.1f, {70,60,58}, {230,90,40}, .22f, 0, 2, 1 },
    /* toxic   */ { { {92,84,24}, {150,138,44}, {196,180,78}, {172,166,96}, {226,220,150} }, { 10, 84, 128, 168, 230 }, 1.2f, 1.6f, {232,226,160}, {210,210,110}, .75f, 1.6f, 2, 0 },
    /* worked  */ { { {20,34,52}, {44,70,92}, {128,112,86}, {104,96,82}, {162,150,134} }, { 0, 110, 120, 152, 215 }, 1.8f, .7f, {214,206,196}, {170,160,150}, .55f, 0, .92f, 0 },
};
#define PLANETS ((int)(sizeof planets / sizeof planets[0]))
static float hash3(int x, int y, int z, uint32_t seed) {
    uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u ^ seed;
    h = (h ^ h >> 13) * 1274126177u;
    return (float)((h ^ h >> 16) & 0xFFFF) * (1 / 65535.0f);
}
/* points go as arrays, f((float[3]){...}): TinyCC 0.9.27 loses a sum given to a function before another float */
static float noise3(const float *p, uint32_t seed) {   /* value noise, 0-1 */
    float x = p[0], y = p[1], z = p[2];
    int ix = (int)(x + 1024) - 1024, iy = (int)(y + 1024) - 1024, iz = (int)(z + 1024) - 1024;
    float fx = x - ix, fy = y - iy, fz = z - iz, v[2];
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy); fz = fz * fz * (3 - 2 * fz);
    for (int k = 0; k < 2; k++) {
        float a = hash3(ix, iy, iz + k, seed), b = hash3(ix + 1, iy, iz + k, seed), c = hash3(ix, iy + 1, iz + k, seed), d = hash3(ix + 1, iy + 1, iz + k, seed);
        a += (b - a) * fx; c += (d - c) * fx;
        v[k] = a + (c - a) * fy;
    }
    return v[0] + (v[1] - v[0]) * fz;
}
static float fbm(const float *p, uint32_t seed, int octaves) {
    float s = 0, a = 1, t = 0, q[3] = { p[0], p[1], p[2] };
    for (int i = 0; i < octaves; i++) {
        s += noise3(q, seed + (uint32_t)i * 7919u) * a;
        t += a;
        a *= 0.52f;
        q[0] = q[0] * 2 + 3.7f; q[1] = q[1] * 2 + 1.3f; q[2] = q[2] * 2 + 5.1f;
    }
    return s / t;
}
static float seed_part(uint32_t seed, int n) { return hash3(n, 17, 5, seed * 2654435761u); }   /* the planet's own numbers, 0-1 */
static float clamp1(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static uint32_t disc_pixel(int kind, uint32_t seed, float x, float y, int detail) {   /* x, y: -1 to 1 over the picture; premultiplied */
    float c[3], al, r2;
    if (kind >= 32) {   /* a star: white in the middle, its colour round it, then a glow that fades */
        static const uint8_t tint[6][3] = { {255,206,92}, {255,222,140}, {255,168,72}, {255,190,84}, {255,112,64}, {160,196,255} };
        const uint8_t *t = tint[(int)(seed_part(seed, 1) * 5.99f)];
        float d = (float)sqrt(x * x + y * y) / DISC_STAR, e = clamp1((1 - d) * 24 + .5f), g = clamp1((2 - d) * 1.0f), n;
        g = d < 1 ? 1 : g * g * g * .38f;
        n = detail > 3 && d < 1 ? fbm((float[3]){ x * 9.0f + 40.0f, y * 9.0f + 40.0f, 3.0f }, seed, 4) : .5f;
        for (int i = 0; i < 3; i++) {
            float in = 255 - (255 - t[i]) * clamp1(d * d * 1.15f - .25f + (n - .5f) * .5f);
            c[i] = in * e + t[i] * g * (1 - e);
        }
        al = e + g * (1 - e);
    } else {
        const PlanetKind *k = &planets[(kind & 15) % PLANETS];
        float z, px, py, pz, h, li, rim, tilt = (seed_part(seed, 1) - .5f) * 1.6f, spin = seed_part(seed, 2) * 60, f = k->freq * (.8f + .5f * seed_part(seed, 3));
        float ct = (float)cos(tilt), st = (float)sin(tilt), cloud = 0, night, up;
        x /= DISC_PLANET; y /= DISC_PLANET;
        r2 = x * x + y * y;
        if (r2 >= 1) {   /* the air round it, thin */
            float d = ((float)sqrt(r2) - 1) / (1 / DISC_PLANET - 1), l = clamp1((-.62f * x - .5f * y) * .8f + .35f);
            al = d < 1 ? (1 - d) * (1 - d) * .55f * l : 0;
            for (int i = 0; i < 3; i++) c[i] = k->air[i] * al;
        } else {
            z = (float)sqrt(1 - r2);
            px = ct * x - st * y; py = st * x + ct * y; pz = z;   /* its axis leans */
            up = py < 0 ? -py : py;
            if (k->bands > 0) {
                float w = fbm((float[3]){ px * 2.2f + spin, py * 3.0f, pz * 2.2f }, seed, detail);
                h = fbm((float[3]){ px * .35f + spin, py * k->bands * (.8f + .6f * seed_part(seed, 4)) + w * k->warp, pz * .35f }, seed + 1, 3);
                h = h * .86f + w * .14f;
                h = (h - .5f) * 2.1f + .5f;
            } else {
                float wx = fbm((float[3]){ px * 1.3f + 9.0f, py * 1.3f, pz * 1.3f + spin }, seed + 2, 2) - .5f, wy = fbm((float[3]){ px * 1.3f, py * 1.3f + 23.0f, pz * 1.3f + spin }, seed + 3, 2) - .5f;
                h = fbm((float[3]){ px * f + wx * k->warp + spin, py * f + wy * k->warp, pz * f + wx * k->warp }, seed, detail + 1);
                h = (h - .5f) * 2.0f + .5f + (seed_part(seed, 5) - .5f) * .12f;
            }
            h = clamp1(h) * 255;
            {
                int i = 0;
                float u;
                while (i < 3 && h > k->at[i + 1]) i++;
                u = clamp1((h - k->at[i]) / (k->at[i + 1] - k->at[i]));
                for (int j = 0; j < 3; j++) c[j] = k->ramp[i][j] + (k->ramp[i + 1][j] - k->ramp[i][j]) * u;
            }
            if (k->caps < 1) {   /* ice at the poles, a ragged edge */
                float e = clamp1((up - k->caps - (1 - k->caps) * .5f * seed_part(seed, 6) + (noise3((float[3]){ px * 7.0f + 30.0f, py * 7.0f, pz * 7.0f }, seed + 8) - .5f) * .22f) * 12);
                for (int j = 0; j < 3; j++) c[j] += (244 - c[j]) * e;
            }
            for (int j = 0; j < 3; j++) c[j] *= .86f + .28f * seed_part(seed, 10 + j);   /* a tint of its own */
            if (k->clouds > 0) {
                cloud = fbm((float[3]){ px * 2.3f + spin + 50.0f, py * 3.4f, pz * 2.3f }, seed + 5, detail);
                cloud = clamp1((cloud - .60f + k->clouds * .22f) * 5) * .9f;
                for (int j = 0; j < 3; j++) c[j] += (k->cloud[j] - c[j]) * cloud;
            }
            li = -.55f * x - .45f * y + .70f * z;
            night = clamp1(.12f - li * 1.6f);
            li = clamp1(li);
            rim = 1 - z; rim = rim * rim * rim * (.25f + .75f * li);
            for (int j = 0; j < 3; j++) {
                float own = k->glow > 0 && h < k->at[2] ? c[j] * .75f * (1 - cloud) : 0;
                c[j] = c[j] * (.035f + 1.08f * li) + k->air[j] * rim * .75f;
                if (c[j] < own) c[j] = own;
            }
            if ((kind & DISC_LIGHTS) && k->bands <= 0 && night > 0 && h > k->at[1]) {   /* cities, where there is land */
                float q = noise3((float[3]){ px * 26.0f + 70.0f, py * 26.0f, pz * 26.0f }, seed + 6) * noise3((float[3]){ px * 8.0f + 70.0f, py * 8.0f, pz * 8.0f }, seed + 7);
                q = clamp1((q - .46f) * 7) * night * (1 - cloud);
                c[0] += 255 * q; c[1] += 190 * q; c[2] += 96 * q;
            }
            al = 1;
            {   /* never as light as the game's white: its letters and the sight stay clear over the clouds */
                float m = c[0] > c[1] ? c[0] : c[1];
                if (c[2] > m) m = c[2];
                if (m > DISC_LIGHT) { m = (DISC_LIGHT + (m - DISC_LIGHT) * .25f) / m; for (int j = 0; j < 3; j++) c[j] *= m; }
            }
        }
    }
    {
        uint32_t v = (uint32_t)(clamp1(al) * 255 + .5f) << 24;
        for (int i = 0; i < 3; i++) v |= (uint32_t)(c[i] < 0 ? 0 : c[i] > 255 ? 255 : c[i]) << (16 - 8 * i);
        return v;
    }
}
typedef struct {
    int kind, size, row, top;   /* size: the stage being made (0: none), from row; top: the largest level ready */
    uint32_t seed;
    unsigned stamp;             /* changes with the pictures, for video.c */
    uint32_t *level[DISC_LEVELS];
} DiscPicture;
typedef struct { int x, y, r, n; } Disc;   /* centre and radius in screen pixels; n: its picture */
static DiscPicture disc_pic[DISCS];
static Disc disc_next[DISCS], disc_now[DISCS];   /* as the game draws it, and as it shows it */
static int disc_next_n, disc_now_n;
static void disc_rows(DiscPicture *d, int rows) {   /* the next rows of the stage; the last one makes the smaller levels */
    int k = 0, n = d->size, detail = n > 256 ? 6 : n > 64 ? 5 : 3;
    while (DISC_SIZE >> k != n) k++;
    for (; rows > 0 && d->row < n; rows--, d->row++)
        for (int x = 0; x < n; x++) {
            float fx = (x + .5f) / n * 2 - 1, fy = (d->row + .5f) / n * 2 - 1;
            d->level[k][d->row * n + x] = disc_pixel(d->kind, d->seed, fx, fy, detail);
        }
    if (d->row < n) return;
    d->top = k;
    for (; ++k < DISC_LEVELS; n /= 2)   /* each the one above, halved */
        for (int i = 0; i < n / 2 * (n / 2); i++) {
            const uint32_t *q = d->level[k - 1] + i / (n / 2) * 2 * n + i % (n / 2) * 2;
            uint32_t v = 0;
            for (int s = 0; s < 32; s += 8)
                v |= ((q[0] >> s & 255) + (q[1] >> s & 255) + (q[n] >> s & 255) + (q[n + 1] >> s & 255) + 2) / 4 << s;
            d->level[k][i] = v;
        }
    d->stamp++;
    d->size = d->size < DISC_SIZE ? d->size * 4 : 0;
    d->row = 0;
}
void bg_disc(int n, int x, int y, int r, int kind, uint32_t seed) {   /* [[backgrounds.disc]] at: the game draws its circle */
    DiscPicture *d = &disc_pic[n];
    int i = disc_next_n;
    if (!bg_on) return;
    if (!d->level[0]) {
        size_t all = 0, at = 0;
        for (int k = 0; k < DISC_LEVELS; k++) all += (size_t)(DISC_SIZE >> k) * (DISC_SIZE >> k);
        if (!(d->level[0] = malloc(all * 4))) return;
        for (int k = 1; k < DISC_LEVELS; k++) d->level[k] = d->level[0] + (at += (size_t)(DISC_SIZE >> (k - 1)) * (DISC_SIZE >> (k - 1)));
    }
    if (!d->stamp || d->kind != kind || d->seed != seed) {
        d->kind = kind;
        d->seed = seed;
        d->size = 64;
        d->row = 0;
        disc_rows(d, 64);
    }
    if (r <= 0 || i >= DISCS) return;   /* 0: only its picture, ready for when it is seen */
    for (; i > 0 && disc_next[i - 1].r > r; i--) disc_next[i] = disc_next[i - 1];   /* the far one (small) first */
    disc_next[i] = (Disc){ x, y, r, n };
    disc_next_n++;
}
static float disc_scale(const Disc *d) {   /* a screen pixel in its picture, the whole picture 1 */
    return (disc_pic[d->n].kind >= 32 ? DISC_STAR : DISC_PLANET) * .5f / (d->r + .5f);
}
static int disc_level(const Disc *d, float px) {   /* the level for px pixels of the screen a Spectrum pixel */
    int k = DISC_LEVELS - 1, top = disc_pic[d->n].top;
    float want = px / disc_scale(d);
    while (k > top && (DISC_SIZE >> k) < want) k--;
    return k;
}

/* ---- [backgrounds.solid]: shapes the game draws with lines (Elite's ships), solid before the discs and the sky: in a
 * shape's rows, from its first line to its last; what the game had drawn there by behind_at (the planet's circle, the
 * dust) goes, what it drew after (the letters) stays ---- */
typedef struct {
    uint8_t in[192][32], line[192][32];           /* inside a shape; near its lines */
    uint8_t behind[192][32], under[192][32];      /* the picture at behind_at; as the first shape began */
    uint8_t fill[192][32];      /* a disc the game fills (the sun): the disc's picture instead, what is drawn on it black */
    uint8_t xored[192];         /* the row's lines drawn with XOR */
} Solid;
static Solid solid_next, solid_now;
static short solid_x0[192], solid_x1[192];   /* the shape being drawn: each row's first pixel and the one past its last */
static int solid_open, solid_any;
static void rows_of(uint8_t to[192][32], int buffer) {   /* the game's picture, laid out as the screen, row by row */
    for (int y = 0; y < 192; y++)
        memcpy(to[y], mem + (uint16_t)(buffer + ((y & 0xC0) << 5 | (y & 7) << 8 | (y & 0x38) << 2)), 32);
}
void bg_filled(int buffer) { rows_of(solid_next.fill, buffer); }   /* [[backgrounds.disc]] filled_at: just filled */
void bg_behind(int buffer) { rows_of(solid_next.behind, buffer); }
static void solid_close(void) {   /* the shape is whole: into solid_next */
    for (int y = 0; y < 192; y++) {
        for (int x = solid_x0[y] < 0 ? 0 : solid_x0[y]; x < solid_x1[y] && x < 256; x++) solid_next.in[y][x >> 3] |= 0x80 >> (x & 7);
        solid_x0[y] = 32767;
        solid_x1[y] = 0;
    }
}
void bg_solid_begin(int buffer, int xored) {   /* a shape begins; buffer: the picture the game is drawing */
    if (!solid_open) {
        rows_of(solid_next.under, buffer);
        memset(solid_next.xored, xored, sizeof solid_next.xored);
    }
    solid_open = 1;
    solid_close();
}
void bg_solid_line(int x0, int y0, int x1, int y1) {
    int dx = x1 - x0, dy = y1 - y0, n = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    for (int i = 0; i <= n; i++) {
        int x = n ? x0 + (dx * i * 2 + (dx < 0 ? -n : n)) / (2 * n) : x0, y = n ? y0 + (dy * i * 2 + (dy < 0 ? -n : n)) / (2 * n) : y0;
        if (y < 0 || y > 191) continue;
        if (x < solid_x0[y]) solid_x0[y] = (short)x;
        if (x >= solid_x1[y]) solid_x1[y] = (short)(x + 1);
        for (int k = 0; k < 9; k++) {
            int nx = x + k % 3 - 1, ny = y + k / 3 - 1;
            if (nx >= 0 && nx < 256 && ny >= 0 && ny < 192) solid_next.line[ny][nx >> 3] |= 0x80 >> (nx & 7);
        }
    }
}
void bg_row_shown(int addr) {   /* the game copies this row of its picture to the screen: its shapes are seen from now on */
    int y = (addr >> 5 & 0xC0) | (addr >> 2 & 0x38) | (addr >> 8 & 7);
    if (solid_open) { solid_close(); solid_open = 0; }
    if (y > 191) return;
    memcpy(solid_now.in[y], solid_next.in[y], 32);
    memcpy(solid_now.line[y], solid_next.line[y], 32);
    memcpy(solid_now.under[y], solid_next.under[y], 32);
    memcpy(solid_now.behind[y], solid_next.behind[y], 32);
    memcpy(solid_now.fill[y], solid_next.fill[y], 32);
    solid_now.xored[y] = solid_next.xored[y];
    memset(solid_next.behind[y], 0, 32);
    memset(solid_next.fill[y], 0, 32);
    memset(solid_next.in[y], 0, 32);
    memset(solid_next.line[y], 0, 32);
    solid_any = 1;
}
void bg_shown(void) {   /* [backgrounds] show_at: the picture just drawn goes to the screen, its discs with it */
    memcpy(disc_now, disc_next, sizeof disc_now);
    disc_now_n = disc_next_n;
    disc_next_n = 0;
}

/* A QOI image (qoiformat.org) of len bytes at q into b->img (0xAARRGGBB, top row first; a background's alpha is
 * 255 but in a cut-out of [backgrounds] layers, the bezel's is its window): 1 if done */
static int qoi_decode(const uint8_t *q, long len, Background *b) {
    uint32_t index[64] = { 0 };
    uint8_t r = 0, g = 0, bl = 0, a = 255;
    long p = 14, n;
    int run = 0;
    if (len < 22 || memcmp(q, "qoif", 4)) return 0;
    b->w = q[4] << 24 | q[5] << 16 | q[6] << 8 | q[7];
    b->h = q[8] << 24 | q[9] << 16 | q[10] << 8 | q[11];
    n = (long)b->w * b->h;
    if (b->w <= 0 || b->h <= 0 || n > 64L << 20 || !(b->img = malloc((size_t)n * 4))) return 0;
    for (long i = 0; i < n; i++) {
        if (run) run--;
        else if (p < len - 8) {
            int c = q[p++];
            if (c == 0xFE) { r = q[p]; g = q[p + 1]; bl = q[p + 2]; p += 3; }
            else if (c == 0xFF) { r = q[p]; g = q[p + 1]; bl = q[p + 2]; a = q[p + 3]; p += 4; }
            else if (c >> 6 == 0) { uint32_t v = index[c]; r = v >> 16; g = v >> 8; bl = (uint8_t)v; a = v >> 24; }
            else if (c >> 6 == 1) { r += (c >> 4 & 3) - 2; g += (c >> 2 & 3) - 2; bl += (c & 3) - 2; }
            else if (c >> 6 == 2) {
                int c2 = q[p++], vg = (c & 63) - 32;
                r += vg - 8 + (c2 >> 4); g += vg; bl += vg - 8 + (c2 & 15);
            }
            else run = c & 63;
            index[(r * 3 + g * 5 + bl * 7 + a * 11) & 63] = (uint32_t)a << 24 | r << 16 | g << 8 | bl;
        }
        b->img[i] = (uint32_t)a << 24 | r << 16 | g << 8 | bl;
    }
    return 1;
}
/* The pictures are read from the .zxbg when wanted (the user, 2026-12-21, for the Shield: "Mi preoccupa su Shield", with
   Jet Set Willy's 61 rooms at 4x: 2 MB each), at most BG_CACHE kept decoded: the least lately used goes for a new one */
#define BG_CACHE 8
static char bg_path[MAX_PATH];
static long bg_off[MAXBG + 1];   /* each picture's place in the file; the last, the file's end */
static int bg_count, bg_file_count;   /* select's pictures; the file's (the same without layers) */
static int bg_tinted[MAXBG];          /* the colour each was decoded in (game_bg_tint) */
static unsigned bg_used[MAXBG], bg_clock, bg_stamp[MAXBG], bg_stamps;   /* stamp: a new decoding (video.c's texture follows it) */
static void bg_small(Background *b) {   /* small: the average of the image pixels under each Spectrum pixel */
    int sw = game_bg_size[0], sh = game_bg_size[1];
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
            int x0 = x * b->w / sw, x1 = (x + 1) * b->w / sw, y0 = y * b->h / sh, y1 = (y + 1) * b->h / sh, n;
            unsigned r = 0, g = 0, bl = 0;
            if (x1 == x0) x1++;
            if (y1 == y0) y1++;
            for (int v = y0; v < y1; v++)
                for (int u = x0; u < x1; u++) {
                    uint32_t c = b->img[v * b->w + u];
                    r += c >> 16 & 255; g += c >> 8 & 255; bl += c & 255;
                }
            n = (x1 - x0) * (y1 - y0);
            b->small[y * sw + x] = 0xFF000000 | (r / n) << 16 | (g / n) << 8 | bl / n;
        }
}
static int bg_get(int i);
/* [backgrounds] panel picture: picture i as the file has it, only the part above the panel (the panel's own: only the panel),
   made as tall as the area with the panel under it; above the panel's own, black */
static int bg_add_panel(int i) {
    Background *b = &bgs[i];
    const Background *p = &bgs[game_bg_panel[2]];
    int h = b->w * game_bg_size[1] / game_bg_size[0], top = b->w * (game_bg_panel[0] - game_bg_area[1]) / game_bg_size[0], own = b == p;
    uint32_t *img;
    if (!own && (!p->img || p->w != b->w || p->h != h)) return 0;
    if (!(img = malloc((size_t)b->w * h * 4))) return 0;
    for (int y = 0; y < h; y++) {
        const uint32_t *row = own ? y >= top && y - top < b->h ? b->img + (size_t)(y - top) * b->w : NULL
                                  : y >= top ? p->img + (size_t)y * b->w : y < b->h ? b->img + (size_t)y * b->w : NULL;
        if (row) memcpy(img + (size_t)y * b->w, row, (size_t)b->w * 4);
        else for (int x = 0; x < b->w; x++) img[(size_t)y * b->w + x] = 0xFF000000;
    }
    free(b->img);
    b->img = img;
    b->h = h;
    return 1;
}
static int bg_read(FILE *f, int k, Background *b) {   /* the file's picture k decoded into b: 1 */
    long len = k >= 0 && k < bg_file_count ? bg_off[k + 1] - bg_off[k] : 0;
    uint8_t *d = len > 22 ? malloc((size_t)len) : NULL;
    int ok = d && !fseek(f, bg_off[k], SEEK_SET) && fread(d, 1, (size_t)len, f) == (size_t)len && qoi_decode(d, len, b);
    free(d);
    return ok;
}
/* [backgrounds] layers: picture i made of the file's: a cut-out in the hour's light over a sky (its rows moved up, mirrored
   below its end), with the moon added where this level wants it */
static int bg_layer(FILE *f, int i, Background *b) {
    const int *l = game_bg_layer[i];
    Background sky = { 0 }, moon = { 0 };
    int sw = game_bg_size[0], sh = game_bg_size[1];
    int ok = bg_read(f, l[0], b) && (b->sky = malloc((size_t)sw * sh)) && bg_read(f, l[1], &sky) && sky.w == b->w && sky.h == b->h
             && (l[6] < 0 || (bg_read(f, l[6], &moon) && moon.w == b->w && moon.h == b->h));
    for (int i = 0; ok && i < sw * sh; i++) b->sky[i] = b->img[(size_t)((i / sw * 2 + 1) * b->h / (sh * 2)) * b->w + (i % sw * 2 + 1) * b->w / (sw * 2)] >> 24 < 128;
    for (int y = 0; ok && y < b->h; y++) {
        int up = l[2] * b->w / game_bg_size[0], v = y + up < b->h ? y + up : 2 * b->h - 2 - y - up, my = y - l[8] * b->w / game_bg_size[0];
        for (int x = 0; x < b->w; x++) {
            uint32_t *p = &b->img[(size_t)y * b->w + x], s = sky.img[(size_t)v * b->w + x], m = 0, c = *p, a = c >> 24, out = 0xFF000000;
            int mx = x - l[7] * b->w / game_bg_size[0];
            if (moon.img && mx >= 0 && mx < b->w && my >= 0 && my < b->h) m = moon.img[(size_t)my * b->w + mx];
            for (int k = 0; k < 3; k++) {
                int sh = 16 - 8 * k;
                uint32_t behind = (s >> sh & 255) + (m >> sh & 255), v8 = (((c >> sh & 255) * (uint32_t)l[3 + k] >> 8) * a + (behind > 255 ? 255 : behind) * (255 - a) + 127) / 255;
                out |= (v8 > 255 ? 255 : v8) << sh;
            }
            *p = out;
        }
    }
    free(sky.img);
    free(moon.img);
    return ok;
}
/* [backgrounds] tint: the picture's light in the room's colour c, as much as each pixel's alpha lacks from 255; all opaque then */
static void bg_colour(Background *b, int c) {
    static const short to[8][3] = { {0}, {141, 188, 470}, {406, 122, 101}, {349, 105, 349}, {73, 291, 102}, {69, 261, 275}, {243, 214, 54}, {0} };   /* 256ths of the light */
    const short *k = to[c & 7];
    for (long i = 0, n = (long)b->w * b->h; i < n; i++) {
        uint32_t p = b->img[i], s = k[1] ? 255 - (p >> 24) : 0, light, out = 0xFF000000;
        if (s) {
            light = ((p >> 16 & 255) * 77 + (p >> 8 & 255) * 151 + (p & 255) * 28) >> 8;
            for (int j = 0; j < 3; j++) {
                uint32_t v = ((p >> (16 - 8 * j) & 255) * (255 - s) + (light * (uint32_t)k[j] >> 8) * s) / 255;
                out |= (v > 255 ? 255 : v) << (16 - 8 * j);
            }
            b->img[i] = out;
        } else b->img[i] = p | out;
    }
}
static void bg_drop(Background *b) {
    free(b->img); free(b->small); free(b->sky);
    b->img = b->small = NULL;
    b->sky = NULL;
}
static int bg_get(int i) {   /* picture i decoded, in the colour wanted now: 1; read from the file if it is not */
    Background *b;
    FILE *f;
    int n = 0, old = -1, tint = game_bg_tint();
    if (i < 0 || i >= bg_count) return 0;
    b = &bgs[i];
    if (b->img && bg_tinted[i] == tint) { bg_used[i] = ++bg_clock; return 1; }
    if (b->img) bg_drop(b);
    if (game_bg_panel[2] >= 0 && i != game_bg_panel[2]) bg_get(game_bg_panel[2]);   /* first: it is the one used last, so it stays */
    for (int k = 0; k < bg_count; k++)
        if (bgs[k].img) { n++; if (old < 0 || bg_used[k] < bg_used[old]) old = k; }
    if (n >= BG_CACHE && old >= 0) bg_drop(&bgs[old]);
    if (!(f = fopen(bg_path, "rb"))) return 0;
    if (!(game_bg_layers ? bg_layer(f, i, b) : bg_read(f, i, b)) || (game_bg_panel[2] >= 0 && !bg_add_panel(i))) {
        fclose(f); free(b->img); free(b->sky); b->img = NULL; b->sky = NULL; return 0;
    }
    fclose(f);
    if (!(b->small = malloc((size_t)game_bg_size[0] * game_bg_size[1] * 4))) { free(b->img); free(b->sky); b->img = NULL; b->sky = NULL; return 0; }
    if (tint >= 0) bg_colour(b, tint);
    bg_tinted[i] = tint;
    bg_small(b);
    bg_used[i] = ++bg_clock;
    bg_stamp[i] = ++bg_stamps;
    return 1;
}
static void load_backgrounds(void) {   /* the file's index only: where each picture is */
    uint8_t h[8 + 4 * MAXBG];
    long len;
    int count;
    FILE *f;
    video_own_file(".zxbg", "backgrounds.zxbg", bg_path);
    if (!game_backgrounds || !(f = fopen(bg_path, "rb"))) return;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 8 || fread(h, 1, 8, f) != 8 || memcmp(h, "ZXBG", 4) || (h[4] | h[5] << 8) != 1) { fclose(f); return; }
    count = h[6] | h[7] << 8;
    if (count > MAXBG) count = MAXBG;
    if (count > game_backgrounds) count = game_backgrounds;
    if (fread(h + 8, 4, (size_t)count, f) != (size_t)count) { fclose(f); return; }
    fclose(f);
    for (int i = 0; i < count; i++) {
        bg_off[i] = (long)(h[8 + 4 * i] | h[9 + 4 * i] << 8 | h[10 + 4 * i] << 16 | (uint32_t)h[11 + 4 * i] << 24);
        if (bg_off[i] >= len) { count = i; break; }
    }
    bg_off[count] = len;
    for (int i = 0; i + 1 < count; i++)   /* a picture ends where the next begins (pack_backgrounds writes them in order) */
        if (bg_off[i + 1] < bg_off[i]) { count = i + 1; bg_off[count] = len; break; }
    bg_file_count = count;
    bg_count = game_bg_layers ? game_bg_layers < MAXBG ? game_bg_layers : MAXBG : count;
}
/* ---- [backgrounds.sky] and the lights of a picture's scene (the user, 2026-12-17: "far passare stelle cadenti in JetPac", then
 * "cerca anche cose in piu' tipiche di ogni gioco") ----
 * Some of the stars drawn in the picture twinkle, now and then a shooting star crosses its dark part (or falls to the ground:
 * the moon has no air); lamps blink, a lighthouse turns, searchlights swing, a helicopter passes. All soft points
 * of light added behind the game, faint enough that nobody takes one for a thing of the game's. Nothing of the game is read or
 * written. frame_no drives them (a pause stops them); their own random numbers, fixed in test runs */
#define TWINKLES 96
#define TRAFFICS 4
static struct { float x, y; int period, phase; } twinkle[TWINKLES];   /* picture pixels (Spectrum's); frames */
static struct { float x, y, dx; unsigned from, next; int on; } traffic[TRAFFICS];
static int twinkle_n, sky_pic = -1, shoot_len;                        /* shoot_len: frames the star lasts, 0 none now */
static unsigned shoot_from, shoot_next, sky_last;
static float shoot_x, shoot_y, shoot_dx, shoot_dy;                    /* where it starts; pixels a frame */
static uint32_t sky_seed;
static VideoSpark *spark_out;                                         /* this frame's, in frame pixels */
static int spark_n, spark_hide = -1;                                  /* spark_hide: the traffic drawn now, for its behind */
static const uint8_t *spark_sky;                                      /* the picture's sky */
static const Background *sky_bg;                                      /* the picture itself */
static int sky_rand(int n) {
    if (!sky_seed) sky_seed = test_frames ? 2463534242u : (uint32_t)SDL_GetPerformanceCounter() | 1;   /* not time(): the Linux package's TinyCC has no time.h */
    sky_seed ^= sky_seed << 13; sky_seed ^= sky_seed >> 17; sky_seed ^= sky_seed << 5;
    return (int)(sky_seed % (unsigned)n);
}
/* a light at p: x, y in the picture, radius, 0-1 (an array: TinyCC, as noise3) */
static void spark(const float *p, int tint) {
    float x = p[0] - bg_x, y = p[1] - bg_y, r = p[2];
    int w = game_bg_size[0];
    if (spark_hide >= 0 && game_bg_traffic_behind(spark_hide, sky_pic, p[0], p[1])) return;
    if (spark_hide >= 0 && spark_sky && (p[0] < 0 || p[1] < 0 || p[0] >= w || p[1] >= game_bg_size[1] || !spark_sky[(int)p[1] * w + (int)p[0]])) return;   /* behind the cut-out: seen through its windows */
    if (w > game_bg_area[2]) {   /* it wraps round: the turn nearest the window */
        while (x < -w / 2) x += w;
        while (x >= w / 2 + game_bg_area[2]) x -= w;
    }
    if (spark_n >= VIDEO_SPARKS || p[3] < .012f || x < -r || y < -r || x > game_bg_area[2] + r || y > game_bg_area[3] + r) return;
    spark_out[spark_n].x = x + game_bg_area[0] + BORDER;
    spark_out[spark_n].y = y + game_bg_area[1] + BORDER;
    spark_out[spark_n].r = r;
    spark_out[spark_n].light = p[3];
    spark_out[spark_n++].tint = tint;
}
static int sky_light(const Background *b, int x, int y) {   /* 0-255; outside the picture: light */
    uint32_t c;
    if (game_bg_size[0] > game_bg_area[2]) x = (x % game_bg_size[0] + game_bg_size[0]) % game_bg_size[0];
    if (x < 0 || y < 0 || x >= game_bg_size[0] || y >= game_bg_size[1]) return 255;
    c = b->small[y * game_bg_size[0] + x];
    return (int)((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10;
}
static int sky_dark(const Background *b, int x, int y) {    /* dark there, but for a lone star */
    int least = 255;
    for (int k = 0; k < 9; k++) {
        int v = sky_light(b, x + (k % 3 - 1) * 2, y + (k / 3 - 1) * 2);
        if (v < least) least = v;
    }
    return least < game_bg_sky[3];
}
static void sky_stars(const Background *b) {   /* which of the picture's stars twinkle: small, with the dark all round */
    static const signed char ring[8][2] = { {3,0}, {-3,0}, {0,3}, {0,-3}, {2,2}, {-2,2}, {2,-2}, {-2,-2} };
    static struct { short x, y; } found[1024];
    int want = game_bg_sky[0] < TWINKLES ? game_bg_sky[0] : TWINKLES, dark = game_bg_sky[3], n = 0, bright;
    int rows = game_bg_sky[8] ? game_bg_sky[8] : game_bg_size[1];
    twinkle_n = 0;
    for (int faint = 0; faint < 2; faint++) {               /* the faint ones after the bright, for want of others */
        for (int y = 3; y < game_bg_size[1] - 3 && y < rows; y++)
            for (int x = 3; x < game_bg_size[0] - 3 && n < 1024; x++) {
                int v = sky_light(b, x, y), ok = faint ? v > dark - 4 && v <= dark + 12 : v > dark + 12;
                for (int k = 0; k < 9 && ok; k++) ok = sky_light(b, x + k % 3 - 1, y + k / 3 - 1) <= v;
                for (int k = 0; k < 8 && ok; k++) ok = sky_light(b, x + ring[k][0], y + ring[k][1]) < (v < dark + 8 ? v - 8 : dark);
                if (ok) { found[n].x = (short)x; found[n++].y = (short)y; }
            }
        if (!faint) bright = n;
    }
    for (int tries = 0; n && tries < 6000 && twinkle_n < want; tries++) {
        int i = bright && tries < 3000 ? sky_rand(bright) : sky_rand(n), x = found[i].x, y = found[i].y, seen = 0, ok = 1;
        for (int k = 0; k < twinkle_n && ok; k++) {
            float dx = twinkle[k].x - x, dy = twinkle[k].y - y;
            ok = dx * dx + dy * dy > 144;
        }
        if (!ok) continue;
        for (int j = 0; j < b->h / game_bg_size[1]; j++)       /* its brightest pixel in the large picture */
            for (int k = 0; k < b->w / game_bg_size[0]; k++) {
                int px = x * b->w / game_bg_size[0] + k, py = y * b->h / game_bg_size[1] + j, v = (int)(b->img[py * b->w + px] >> 8 & 255);
                if (v < seen) continue;
                seen = v;
                twinkle[twinkle_n].x = (px + .5f) * game_bg_size[0] / b->w;
                twinkle[twinkle_n].y = (py + .5f) * game_bg_size[1] / b->h;
            }
        twinkle[twinkle_n].period = 170 + sky_rand(280);
        twinkle[twinkle_n++].phase = sky_rand(450);
    }
}
static void sky_shoot(const Background *b) {   /* a path for the next one: all of it in the dark, from the upper half */
    int top = game_bg_fill_top > game_bg_area[1] ? game_bg_fill_top - game_bg_area[1] : 0;   /* under the panel */
    for (int tries = 0; tries < 200; tries++) {
        int len = 34 + sky_rand(16), left = sky_rand(2), ok = 1, dark;
        float slope = (22 + sky_rand(48)) * .01f, speed = 1.9f + sky_rand(80) * .01f;
        shoot_y = (float)(top + 4 + sky_rand((game_bg_area[3] - top) * 45 / 100)) + bg_y;
        if (game_bg_sky[6]) {    /* to the ground */
            slope += .55f;
            speed *= 1.15f;
            len = (int)((game_bg_sky[5] + sky_rand(game_bg_sky[6] - game_bg_sky[5] + 1) - shoot_y) / (speed * slope));
        }
        shoot_dx = left ? -speed : speed;
        shoot_dy = speed * slope;
        shoot_x = (float)(game_bg_area[2] * (left ? 35 + sky_rand(60) : 5 + sky_rand(60)) / 100) + bg_x;
        dark = game_bg_sky[6] ? len * 6 / 10 : len;      /* the hills are light: only the sky's part must be dark */
        for (int i = 0, seen = 0; i <= dark && ok; i++) {
            int x = (int)(shoot_x + shoot_dx * i), y = (int)(shoot_y + shoot_dy * i);
            ok = sky_dark(b, x, y) && (!game_bg_sky[8] || y < game_bg_sky[8]);
            seen += !game_bg_sky[9] || sky_light(b, x, y) >= game_bg_sky[9];
            if (i == dark && seen * 5 < dark * 3) ok = 0;      /* behind the trees most of its way */
        }
        if (game_bg_sky[6]) {   /* it must be seen to land */
            float end = shoot_x + shoot_dx * len - bg_x;
            ok = ok && end > 14 && end < game_bg_area[2] - 14;
        }
        if (!ok || len < 12) continue;
        shoot_len = len;
        shoot_from = frame_no;
        return;
    }
}
static void sky_star(void) {   /* the shooting star now; after its end on the ground, the flash and some dust */
    float t = (float)(frame_no - shoot_from), e, step = (float)sqrt(shoot_dx * shoot_dx + shoot_dy * shoot_dy), back;
    if (t > shoot_len) {
        float a = t - shoot_len, x = shoot_x + shoot_dx * shoot_len, y = shoot_y + shoot_dy * shoot_len;
        float f = a < 14 ? 1 - a / 14 : 0, d = a / 60;
        if (!game_bg_sky[6]) return;
        spark((float[4]){ x, y, 2.6f + a * .3f, f }, 0);
        spark((float[4]){ x, y, 6 + a * .9f, f * .35f }, 0);
        for (int i = 0; i < 12 && d < 1; i++) {       /* thrown up and falling back, slowly: a sixth of the Earth's pull */
            float vx = (hash3(i, (int)shoot_from, 1, 5) - .5f) * .5f, vy = .1f + hash3(i, (int)shoot_from, 2, 5) * .26f, up = vy * a - .005f * a * a;
            if (up > 0) spark((float[4]){ x + vx * a, y - up, .9f, (1 - d) * .45f }, 0);
        }
        return;
    }
    e = game_bg_sky[6] ? (t < 8 ? t / 8 : 1) : (float)sin(t * 3.14159f / shoot_len);
    back = t * step < 30 ? t * step : 30;      /* the tail, pixels: never from before its start */
    if (game_bg_sky[6] && back > 12) back = 12;
    for (int i = 0; i < 48; i++) {
        float f = i / 47.0f, d = t - back * f / step, faded = (1 - f) * (1 - f) * .5f;
        if (game_bg_sky[9] && sky_light(sky_bg, (int)(shoot_x + shoot_dx * d), (int)(shoot_y + shoot_dy * d)) < game_bg_sky[9]) continue;   /* a tree in front */
        spark((float[4]){ shoot_x + shoot_dx * d, shoot_y + shoot_dy * d, i ? 1.0f - f * .55f : 1.9f, e * (i ? faded : .6f) }, 0);
    }
}
static void life_beam(const float *v, int kind, int tint) {   /* a cone of light from v[0], v[1]: wider and fainter further on */
    float a = (float)frame_no * 6.28319f / (v[3] * 50), across = 1, dx, dy = 0, bright = .19f, d = 2;
    if (kind == 1) {        /* a lighthouse: turning all round, seen from the side; towards us a flash */
        float us = (float)sin(a);
        dx = (float)cos(a);
        across = dx < 0 ? -dx : dx;
        dy = -across * (float)tan(v[4] * .0174533f);     /* raised a little: it rakes the sky */
        if (us > 0) {
            float f = us * us * us * us;
            f *= f * f;
            spark((float[4]){ v[0], v[1], 3 + f * 6, f * .7f }, tint);
            spark((float[4]){ v[0], v[1], 2 + f * 22, f * .14f }, tint);
        } else bright *= 1 + us * .45f;      /* away from us: a little fainter */
    } else {                /* a searchlight: to and fro */
        float s = (v[4] + v[5]) * .5f + (v[5] - v[4]) * .5f * (float)sin(a);
        dx = (float)cos(s * .0174533f);
        dy = -(float)sin(s * .0174533f);
        spark((float[4]){ v[0], v[1], 2.4f, .7f }, tint);
    }
    while (d < v[2]) {
        float r = 1 + d * .085f, f = 1 - d / v[2];
        spark((float[4]){ v[0] + dx * d, v[1] + dy * d, r, bright * f * (.08f + .92f * across) }, tint);   /* end on, its points come together */
        d += r * .55f;
    }
}
static void life_birds(const float *p, int count, unsigned seed, int tint) {   /* p: the first one's place, its frames so far, 1 to the right, -1 to the left */
    float dir = p[3], t = p[2], up = (float)sin(t * .021f) > .35f ? .22f : (float)sin(t * .38f);     /* all together (the user: "tutti all'unisono"); now and then the wings held still */
    for (int i = 0; i < count; i++) {
        float a = hash3(i, (int)seed, 1, 41), b = hash3(i, (int)seed, 2, 41);
        float back = ((i + 1) / 2) * (7.5f + a * 3), side = (i & 1 ? 1 : -1) * ((i + 1) / 2) * (2.5f + b * 1.0f);   /* one behind the other, on two lines */
        float x = p[0] - dir * back, y = p[1] + side + (float)sin(t * .012f) * 2.5f, span = 3.1f + a * 1.1f;
        for (int k = 0; k < 4; k++) spark((float[4]){ x + dir * (k - 1.6f) * .55f, y, .95f, tint == VIDEO_DARK ? .8f : .42f }, tint);
        for (int s = -1; s < 2; s += 2)                                     /* a wing: out from the body, its tip behind */
            for (int k = 1; k <= 8; k++) {
                float f = k / 8.0f, rise = (1.5f * f - .75f * f * f) * up, droop = f * f * .22f;
                spark((float[4]){ x + s * span * f * (1 - .18f * (up < 0 ? -up : up)) - dir * f * f * .9f, y - (rise - droop) * span * .85f, .9f - f * .35f, tint == VIDEO_DARK ? .8f : .42f }, tint);
            }
    }
}
static void life_traffic(int n, const float *v, int kind, int tint, int tick) {   /* v: rows from, to; seconds from, to; pixels a second; birds */
    float t, x, y, w = (float)game_bg_area[2];
    int blink;
    if (tick) {
        if (!traffic[n].next || traffic[n].next > frame_no + (unsigned)(v[3] * 50)) traffic[n].next = frame_no + (unsigned)(v[2] * 15);
        if (!traffic[n].on && frame_no >= traffic[n].next) {
            int left = sky_rand(2);
            traffic[n].on = 1;
            traffic[n].from = frame_no;
            traffic[n].dx = (left ? -v[4] : v[4]) / 50;
            traffic[n].x = bg_x + (left ? w + 8 : -8);
            traffic[n].y = v[0] + sky_rand((int)(v[1] - v[0]) + 1) + bg_y;
        }
    }
    if (!traffic[n].on) return;
    t = (float)(frame_no - traffic[n].from);
    x = traffic[n].x + traffic[n].dx * t;
    y = traffic[n].y;
    if (t * v[4] / 50 > w + (kind == 6 ? 110 : 40)) {       /* across: gone */
        traffic[n].on = 0;
        traffic[n].next = frame_no + (unsigned)((v[2] + sky_rand((int)(v[3] - v[2]) + 1)) * 50);
        return;
    }
    blink = (int)t % 64;
    if (kind == 3) {            /* a helicopter far off: red and green at its sides, a white strobe twice a turn */
        float side = traffic[n].dx < 0 ? -1.9f : 1.9f;
        y += (float)sin(t * .021f) * 1.6f;
        spark((float[4]){ x - side, y, 1.8f, .85f }, 2);
        spark((float[4]){ x + side, y, 1.8f, .75f }, 3);
        if (blink < 4 || (blink > 9 && blink < 14)) spark((float[4]){ x, y - .8f, 3.2f, .95f }, 0);
    } else if (kind == 4) {     /* a ship on the horizon: its lamps, and them on the water */
        spark((float[4]){ x, y, 1.3f, .75f }, 1);
        spark((float[4]){ x + 2.4f, y, 1.0f, .5f }, 1);
        spark((float[4]){ x - 2.6f, y - 1.2f, 1.0f, .6f }, 2);
        for (int i = 1; i < 5; i++) spark((float[4]){ x + (float)sin(t * .09f + i * 2) * .6f, y + i * 1.3f, 1.0f, .3f - i * .05f }, 1);
    } else if (kind == 6) {     /* birds: a loose skein, seen far off */
        life_birds((float[4]){ x, y, t, traffic[n].dx < 0 ? -1.0f : 1.0f }, 1 + (int)(hash3((int)traffic[n].from, 1, 0, 31) * v[5]), traffic[n].from, tint);
    } else {                    /* a satellite: one steady point, brighter half way */
        float f = t * v[4] / 50 / w;
        spark((float[4]){ x, y + t * .008f, 1.1f, .25f + .5f * (float)sin(clamp1(f) * 3.14159f) }, 0);
    }
}
static void life_ray(const float *v, int n, int tint) {   /* a sunbeam under water: wide, faint, swaying, now stronger now weaker */
    float a = (float)frame_no * 6.28319f / (v[3] * 50) + n * 1.7f, s = (v[4] + v[5]) * .5f + (v[5] - v[4]) * .5f * (float)sin(a);
    float dx = (float)cos(s * .0174533f), dy = -(float)sin(s * .0174533f), bright = .052f + .034f * (float)sin(a * 1.63f + n), d = 4;
    while (d < v[2]) {
        float r = 6 + d * .06f, f = 1 - d / v[2], in = d < 24 ? d / 24 : 1;
        spark((float[4]){ v[0] + dx * d, v[1] + dy * d, r, bright * f * in }, tint);
        d += r * .42f;      /* close together, or the beam's edge is scalloped */
    }
}
static void life_glints(const float *v, int tint) {   /* the surface: each glint a moment, then elsewhere */
    for (int i = 0; i < (int)v[4]; i++) {
        unsigned len = 40 + i * 7 % 45, t = frame_no + i * 37, k = t / len;
        float f = (float)(t % len) / len, x = v[0] + hash3(i, (int)k, 1, 77) * v[2], y = v[1] + hash3(i, (int)k, 2, 77) * v[3];
        float l = (float)sin(f * 3.14159f) * (.25f + .5f * hash3(i, (int)k, 3, 77));
        for (int j = -1; j < 2; j++) spark((float[4]){ x + j * 1.5f, y + j * .3f, j ? 1.1f : 1.6f, j ? l * .5f : l }, tint);
    }
}
static void life_motes(const float *v) {   /* specks hanging in the water, nearer than the picture: they slide a little more */
    float w = (float)game_bg_area[2] + 8, h = (float)(game_bg_panel[0] - game_bg_area[1] < game_bg_area[3] ? game_bg_panel[0] - game_bg_area[1] : game_bg_area[3]) + 8;   /* not on the panel */
    for (int i = 0; i < (int)v[0]; i++) {
        float t = (float)frame_no, sx = .02f + .05f * hash3(i, 3, 0, 9), sy = .012f + .03f * hash3(i, 4, 0, 9);
        float x = (float)fmod(hash3(i, 1, 0, 9) * w + t * (i & 1 ? sx : -sx) - bg_x * .5f + 64 * w, w) - 4;
        float y = (float)fmod(hash3(i, 2, 0, 9) * h + t * sy - bg_y * .5f + 64 * h, h) - 4, l = .16f + .12f * (float)sin(t * .03f + i * 2);
        spark((float[4]){ x + bg_x, y + bg_y, (.9f + .5f * hash3(i, 5, 0, 9)) * v[2], l * v[1] }, 0);   /* v[1], v[2]: motes_light, motes_size; 1: as under water */
    }
}
/* fireflies in v[0], v[1], v[2] wide, v[3] high, v[4] of them, on the pictures in v[5]'s bits (0: all): each lingers round
   a place that slowly moves, on small loops of its own; dark most of the time, now and then a soft flash, rising a little
   while it lasts (the user: "le lucciole col loro tipico andamento") */
static void life_fireflies(const float *v, int tint) {
    float t = (float)frame_no / 50;
    if (v[5] != 0 && !((unsigned)v[5] >> sky_pic & 1)) return;
    for (int i = 0; i < (int)v[4]; i++) {
        float a = hash3(i, 1, 0, 53), b = hash3(i, 2, 0, 53), c = hash3(i, 3, 0, 53), d = hash3(i, 4, 0, 53);
        float period = 5.5f + 4 * c, s = t + d * period;   /* the sum first: TinyCC 0.9.27 made fmod(t + d * period, period) 0, none lit */
        float u = (float)fmod(s, period), k = (float)floor(s / period);
        float lit = u < .6f ? u / .6f : u < 2.2f ? 1 : u < 3.4f ? 1 - (u - 2.2f) / 1.2f : 0, x, y;   /* about 3 s (the user: "devono durare di più") */
        if (lit <= 0 || hash3(i, (int)k, 5, 53) < .2f) continue;    /* dark; and now and then a flash left out */
        x = v[0] + v[2] * (.5f + .42f * (float)sin(t * (.009f + .006f * a) + a * 40))
            + 13 * (float)sin(t * (.45f + .2f * b) + c * 40) + 6 * (float)sin(t * (1.2f + .4f * c) + a * 40);
        y = v[1] + v[3] * (.5f + .38f * (float)sin(t * (.008f + .006f * b) + b * 40))
            + 8 * (float)sin(t * (.55f + .2f * d) + d * 40) + 3 * (float)sin(t * (1.6f + .5f * a) + b * 40)
            - (u < 3.4f ? u * 1.2f : 0);                              /* up while it glows */
        lit *= lit;
        spark((float[4]){ x, y, .8f, .95f * lit }, tint == 3 ? 1 : tint);   /* the core a warmer yellow, the glow green */
        spark((float[4]){ x, y, 2.6f, .32f * lit }, tint);
        spark((float[4]){ x, y, 6.5f, .08f * lit }, tint);
    }
}
/* a crystal's shine at v[0], v[1], v[2] its radius, on the pictures in v[3]'s bits (0: all), a beat every v[4] seconds, v[5] on: all of it glows, swelling and
   fading in a slow beat (the user, the Uranium Workings: "un cristallo verde luccicante"; "più luminosi nel complesso,
   no dei punti all'interno"; "un po' di meno e più pulsante"; "nel punto minimo devono essere spenti": the picture's
   crystal is painted unlit, all its light is this, none at the bottom of the beat) */
static void life_shine(const float *v, int tint) {
    float t = (float)frame_no / 50 + v[5], f = .5f + .5f * (float)sin((float)fmod(t, v[4]) * 6.28319f / v[4]);
    if (v[3] != 0 && !((unsigned)v[3] >> sky_pic & 1)) return;
    f = f * (float)sqrt(f);       /* longer dim, a rounder peak */
    spark((float[4]){ v[0], v[1], v[2] * 1.3f, .5f * f }, tint);
    spark((float[4]){ v[0], v[1], v[2] * 3.2f, .14f * f }, tint);
}
/* a drop of water from v[0], v[1] (a pipe's mouth, the roof) down to v[2], one every v[3] seconds, on the pictures in
   v[4]'s bits (0: all), v[5] its size (1): it swells where it hangs, falls faster and faster, and splashes (the user, Eugene's Lair: "delle
   gocce d'acqua che cadono dal soffitto"). Pulled at 160 pixels a second a second: a little more than Willy's world */
static void life_drip(const float *v, int tint) {
    float t = (float)frame_no / 50 + v[0] * .37f, u = (float)fmod(t, v[3]), drop = (float)sqrt(2 * (v[2] - v[1]) / 160), grow = v[3] - drop - .4f, z = v[5];
    if (v[4] != 0 && !((unsigned)v[4] >> sky_pic & 1)) return;
    if (grow < .3f) grow = .3f;
    if (u < grow) {         /* hanging, swelling */
        float s = u / grow;
        spark((float[4]){ v[0], v[1] + s * .8f, (.45f + .45f * s) * z, .15f + .4f * s * s }, tint);
    } else if ((u -= grow) < drop) {     /* falling: a short streak behind it */
        float y = v[1] + 80 * u * u, back = 160 * u * .03f;
        spark((float[4]){ v[0], y, .75f * z, .6f }, tint);
        spark((float[4]){ v[0], y - back * .5f, .55f * z, .3f }, tint);
        spark((float[4]){ v[0], y - back, .45f * z, .14f }, tint);
    } else if ((u -= drop) < .35f) {     /* the splash: a ring and two droplets thrown out */
        float f = 1 - u / .35f;
        spark((float[4]){ v[0], v[2], (.6f + u * 6) * z, .3f * f }, tint);
        for (int i = -1; i < 2; i += 2) spark((float[4]){ v[0] + i * 9 * u, v[2] - .5f - 14 * u + 60 * u * u, .5f * z, .5f * f }, tint);
    }
}
/* a flame at v[0], v[1] (the torch's top), v[2] its size (1: about 7 pixels tall): tongues that rise, narrow and redden,
   leaning together as the air moves, and the wall around lit by it, trembling; a size below 0 burns downwards (Pyjamarama's
   upside down room). The torch is painted unlit (Knight Lore,
   the user: "Torce, occhi e gocce") */
static void life_flame(const float *v, int tint) {
    float t = (float)frame_no / 50, s = (float)fabs(v[2]), d = v[2], a = v[0] * 1.7f + v[1];
    float f = .82f + .09f * (float)sin(t * 11.3f + a) + .06f * (float)sin(t * 17.9f + a * 1.7f) + .03f * (float)sin(t * 29 + a * .6f);
    float lean = 1.1f * (float)sin(t * 1.9f + a) + .7f * (float)sin(t * 5.3f + a * 2), tall = 1 + .2f * (float)sin(t * 8.3f + a) + .12f * (float)sin(t * 13.7f + a * 2);
    spark((float[4]){ v[0], v[1] - 2 * d, 24 * s, .13f * f }, tint);          /* the wall */
    spark((float[4]){ v[0], v[1] - 2 * d, 12 * s, .22f * f }, tint);
    for (int i = 0; i < 6; i++) {
        float at = t * 1.7f + i / 6.f + a, u = (float)fmod(at, 1), w = 1 - u;   /* the sum first, as life_fireflies */
        float x = v[0] + (lean * u * 1.3f + .5f * (float)sin(t * 7 + i * 2.1f) * w) * s, y = v[1] - (.6f + u * 6.4f * tall) * d;
        if (u > .45f) spark((float[4]){ x, y, (.7f + 1.7f * w) * s, .5f * w + .08f }, 2);   /* with the yellow: orange */
        spark((float[4]){ x, y, (.7f + 1.7f * w) * s, u > .45f ? .4f * w + .05f : .62f * w + .1f }, tint);
    }
    spark((float[4]){ v[0] + lean * .2f * s, v[1] - 1.5f * d, 1.9f * s, .85f * f }, tint);   /* its heart */
    spark((float[4]){ v[0] + lean * .1f * s, v[1] - 1.1f * d, 1.1f * s, .5f * f }, 0);
}
/* a puff of steam out of a vent at v[0], v[1], a second's jet every v[2] seconds, v[3] on, v[4] its size (1: about 20 pixels up),
   v[5] pixels it leans: rising slower and slower, wider, fainter (Alien 8, the user: "Metti animazioni ad entrambi") */
static void life_steam(const float *v, int tint) {
    float t = (float)frame_no / 50 + v[3], u = (float)fmod(t, v[2]), k = (float)floor(t / v[2]);
    for (int i = 0; i < 22; i++) {
        float age = u - i * .055f, f = age / (1.5f + .9f * hash3(i, (int)k, 2, 61)), a = hash3(i, (int)k, 1, 61) - .5f, up;
        if (age <= 0 || f >= 1) continue;
        up = 1 - (1 - f) * (1 - f);
        spark((float[4]){ v[0] + (a * (4 + 9 * up) + v[5] * up + .8f * f * (float)sin(t * 2.3f + i)) * v[4],
                          v[1] - (13 + 8 * hash3(i, (int)k, 3, 61)) * up * v[4], (.8f + 3.4f * f) * v[4],
                          (age < .12f ? age / .12f : 1) * (1 - f) * .17f }, tint);
    }
}
/* [backgrounds] breath: a puff of bubbles now and then from a place of the game's (the diver's mouth), rising, growing, swaying */
#define BUBBLES 40
static void life_breath(int tick) {
    static struct { float x, y, size, turn; unsigned from; int on; } bubble[BUBBLES];
    static int was_x, was_y, was;
    static unsigned puff;
    int x = 0, y = 0, now = game_bg_breath(&x, &y);
    if (tick) {
        int jx = x - was_x, jy = y - was_y;
        if (now && was && (jx > 20 || jx < -20 || jy > 20 || jy < -20))     /* the view jumped: the water with it */
            for (int i = 0; i < BUBBLES; i++) { bubble[i].x += jx; bubble[i].y += jy; }
        if (now) { was_x = x; was_y = y; }
        was = now;
        if (!puff || puff > frame_no + 1000 || frame_no - puff > (unsigned)(game_bg_breath_every * 50)) puff = frame_no + sky_rand(20);
        if (now && frame_no >= puff && frame_no - puff < 34 && (frame_no - puff) % 5 == 0)
            for (int i = 0; i < BUBBLES; i++)
                if (!bubble[i].on) {
                    bubble[i].on = 1;
                    bubble[i].x = x + (sky_rand(30) - 15) * .1f;
                    bubble[i].y = y + (sky_rand(20) - 10) * .1f;
                    bubble[i].size = .75f + sky_rand(70) * .01f;
                    bubble[i].turn = sky_rand(628) * .01f;
                    bubble[i].from = frame_no;
                    break;
                }
    }
    for (int i = 0; i < BUBBLES; i++) {
        float t, r, l, px, py;
        if (!bubble[i].on) continue;
        t = (float)(frame_no - bubble[i].from);
        if (t > 320) { bubble[i].on = 0; continue; }
        r = bubble[i].size * (1 + t * .0022f);
        l = t > 220 ? (320 - t) / 100 : 1;
        px = bubble[i].x + (float)sin(t * .11f + bubble[i].turn) * (.4f + t * .005f) - game_bg_area[0] + bg_x;
        py = bubble[i].y - t * (.3f + bubble[i].size * .14f) - game_bg_area[1] + bg_y;
        spark((float[4]){ px, py, r * 1.6f, l * .3f }, 0);          /* its body, and the light on it */
        spark((float[4]){ px - r * .35f, py - r * .4f, r * .75f, l * .75f }, 0);
    }
}
/* [[backgrounds.glow]]: a warm halo behind each blob of one ink's pixels of a size (Bruce Lee's lanterns), found in the
   frame each time: gone with the thing (taken), flickering as a flame, each its own way */
static void life_glow(void) {
    static uint8_t seen[256 * 192];
    static int stack[256 * 192];
    memset(seen, 0, sizeof seen);
    for (int g = 0; g < game_bg_glow_n; g++) {
        const BgGlow *k = &game_bg_glow[g];
        uint32_t c1 = palette[k->ink], c2 = palette[k->ink + 8];
        for (int y = 0; y < 192; y++)
            for (int x = 0; x < 256; x++) {
                uint32_t v = pix[(y + BORDER) * SW + x + BORDER];
                int n = 0, x0 = x, x1 = x, y0 = y, y1 = y;
                if (seen[y * 256 + x] || (v >> 24) == 0xFE || ((v | 0xFF000000) != c1 && (v | 0xFF000000) != c2)) continue;
                seen[y * 256 + x] = 1;
                stack[n++] = y * 256 + x;
                while (n) {   /* the blob: its pixels of this ink, touching (corners too) */
                    int at = stack[--n], ax = at & 255, ay = at >> 8;
                    if (ax < x0) x0 = ax; if (ax > x1) x1 = ax; if (ay < y0) y0 = ay; if (ay > y1) y1 = ay;
                    for (int dy = -1; dy < 2; dy++)
                        for (int dx = -1; dx < 2; dx++) {
                            int bx = ax + dx, by = ay + dy, q;
                            uint32_t u;
                            if (bx < 0 || bx > 255 || by < 0 || by > 191 || seen[q = by * 256 + bx]) continue;
                            u = pix[(by + BORDER) * SW + bx + BORDER];
                            if ((u >> 24) == 0xFE || ((u | 0xFF000000) != c1 && (u | 0xFF000000) != c2)) continue;
                            seen[q] = 1;
                            stack[n++] = q;
                        }
                }
                if (x1 - x0 + 1 < k->w0 || x1 - x0 + 1 > k->w1 || y1 - y0 + 1 < k->h0 || y1 - y0 + 1 > k->h1) continue;
                {
                    float px = x0 + (x1 - x0 + 1) * k->ax - game_bg_area[0] + bg_x, py = y0 + (y1 - y0 + 1) * k->ay - game_bg_area[1] + bg_y;
                    float t = (float)frame_no, s = hash3(x0, y0, 7, 3) * 6.283f;
                    float f = .8f + .1f * (float)sin(t * .23f + s) + .06f * (float)sin(t * .61f + s * 1.7f) + .04f * (float)sin(t * 1.73f + s * .6f);
                    spark((float[4]){ px, py, k->r * .45f, .5f * f }, k->tint);
                    spark((float[4]){ px, py, k->r, .26f * f }, k->tint);
                    spark((float[4]){ px, py, k->r * 2.2f, .09f * f }, k->tint);
                }
            }
    }
}
static int sky_sparks(const Background *b, int pic, VideoSpark *out) {   /* this frame's lights */
    int tick = frame_no != sky_last, nt = 0;
    spark_out = out;
    spark_n = 0;
    spark_sky = b->sky;
    sky_bg = b;
    if (game_bg_glow_n) life_glow();      /* on every picture */
    if ((!game_bg_sky[0] && !game_bg_sky[2] && !game_bg_life_n) || !(game_bg_sky[4] == -1 || (pic < 31 && game_bg_sky[4] >> pic & 1))) return spark_n;   /* -1: every picture, however many */
    int stars = game_bg_sky[7] == -1 || (pic < 31 && game_bg_sky[7] >> pic & 1);   /* [backgrounds.sky] stars */
    if (pic != sky_pic) {
        sky_pic = pic;
        shoot_len = 0;
        if (stars) sky_stars(b);
        else twinkle_n = 0;
    }
    if (game_bg_sky[2] && tick && stars) {
        if (!shoot_next || shoot_next > frame_no + game_bg_sky[2] * 50) shoot_next = frame_no + game_bg_sky[1] * 25;   /* the first sooner; a state loaded */
        if (shoot_len && frame_no - shoot_from > (unsigned)shoot_len + (game_bg_sky[6] ? 60 : 0)) shoot_len = 0;
        if (frame_no >= shoot_next) {
            sky_shoot(b);
            shoot_next = frame_no + (game_bg_sky[1] + sky_rand(game_bg_sky[2] - game_bg_sky[1] + 1)) * 50;
        }
    }
    sky_last = frame_no;
    for (int i = 0; i < twinkle_n; i++) {   /* a second's glow now and then */
        int t = (int)((frame_no + twinkle[i].phase) % twinkle[i].period);
        float s = t < 56 ? (float)sin(t * 3.14159f / 56) : 0;
        if (s > 0) spark((float[4]){ twinkle[i].x, twinkle[i].y, 1.1f + s * .9f, s * s * .85f }, 0);
    }
    for (int i = 0; i < game_bg_life_n; i++) {
        const BgLife *l = &game_bg_life[i];
        const float *v = l->v;
        if (!game_bg_life_when(i)) continue;
        if (l->kind == 0) {             /* a lamp: x, y, radius; on so long every so long; after; on the pictures in v[6]'s bits (0: all) */
            float t = (float)fmod(frame_no / 50.0 + v[5], v[3]), f = t < v[4] ? (float)sin(t * 3.14159f / v[4]) : 0;
            if (v[6] != 0 && !((unsigned)v[6] >> sky_pic & 1)) continue;
            f = (float)sqrt(f > 0 ? f : 0);
            spark((float[4]){ v[0], v[1], v[2], f * .9f }, l->tint);
            spark((float[4]){ v[0], v[1], v[2] * 2.6f, f * .22f }, l->tint);
        } else if (l->kind < 3) life_beam(v, l->kind, l->tint);
        else if (l->kind != 10 && l->kind != 11 && l->kind != 12 && v[6] != 0 && !((unsigned)v[6] >> sky_pic & 1)) continue;   /* traffic, ray, glints, motes: on the pictures in v[6]'s bits (0: all) */
        else if (l->kind == 7) life_ray(v, i, l->tint);
        else if (l->kind == 8) life_glints(v, l->tint);
        else if (l->kind == 9) life_motes(v);
        else if (l->kind == 10) life_fireflies(v, l->tint);
        else if (l->kind == 11) life_shine(v, l->tint);
        else if (l->kind == 12) life_drip(v, l->tint);
        else if (l->kind == 13) life_flame(v, l->tint);
        else if (l->kind == 14) life_steam(v, l->tint);
        else if (nt < TRAFFICS) { spark_hide = nt; life_traffic(nt++, v, l->kind, l->tint, tick); spark_hide = -1; }
    }
    if (shoot_len) sky_star();
    if (game_bg_breath_every > 0) life_breath(tick);
    return spark_n;
}
/* for [[backgrounds.hole]] when: pixel x, y lies below the game's own line in its column, i.e. a lit pixel of ink colour
   ink (0-7) between rows top and bottom above it (Horace and the Spiders: the hills' ridge and ground, drawn as lines
   that scroll). Each column's first such row is found once a frame, for up to four (top, bottom, ink) */
int bg_below_ink(int x, int y, int top, int bottom, int ink) {
    static unsigned stamp[4];
    static int key[4], n;
    static uint8_t first[4][256];
    int k = top | bottom << 8 | ink << 16, i;
    if (x < 0 || x > 255 || y <= top) return 0;
    for (i = 0; i < n && key[i] != k; i++) ;
    if (i == n) {
        if (n < 4) n++; else i = 3;
        key[i] = k;
        stamp[i] = frame_no + 1;
    }
    if (stamp[i] != frame_no) {
        stamp[i] = frame_no;
        for (int cx = 0; cx < 256; cx++) {
            int r = 255;
            for (int ry = top; ry < bottom && ry < 192; ry++)
                if ((mem[0x4000 | (ry & 0xC0) << 5 | (ry & 7) << 8 | (ry & 0x38) << 2 | cx >> 3] >> (7 - (cx & 7)) & 1)
                    && (mem[0x5800 + (ry >> 3) * 32 + (cx >> 3)] & 7) == ink) { r = ry; break; }
            first[i][cx] = (uint8_t)r;
        }
        for (int cx = 1; cx < 256; cx++)          /* a column the line does not reach: its neighbour's row */
            if (first[i][cx] == 255) first[i][cx] = first[i][cx - 1];
        for (int cx = 254; cx >= 0; cx--)
            if (first[i][cx] == 255) first[i][cx] = first[i][cx + 1];
    }
    return y > first[i][x];
}
static uint8_t bg_line[6144];      /* [backgrounds.lines]: the screen's bits the scenery's lines set */
void bg_line_mark(uint16_t a, uint8_t v) { if (a >= 0x4000 && a < 0x5800) bg_line[a - 0x4000] |= v; }
void bg_line_clear(void) { memset(bg_line, 0, sizeof bg_line); }
static const uint8_t *bg_clear;   /* [backgrounds] clear: the pixels clear enough of the drawing this frame */
static const uint8_t *bg_reach;   /* [backgrounds] fill: the pixels the area's edges reach this frame */
/* frame pixel x, y shows the background: paper (or border, or ink with game_bg_ink) of a transparent
   colour inside the paper area, or the border with game_bg_border */
static int bg_shows(int x, int y, int qx0, int qy0, int qx1, int qy1, int tmask) {
    uint32_t v = pix[y * SW + x], c0 = v | 0xFF000000;
    int in_border = x < BORDER || x >= BORDER + 256 || y < BORDER || y >= BORDER + 192, show = 0;
    if ((v >> 24) != 0xFE && !game_bg_ink(x - BORDER, y - BORDER)) return 0;   /* only paper (and border) shows it */
    if (in_border && game_bg_border) return 1;
    if (y - BORDER >= game_bg_panel[0]) tmask = game_bg_panel[1];   /* [backgrounds] panel */
    if (x >= qx0 && x < qx1 && y >= qy0 && y < qy1)
        for (int c = 0; c < 8; c++) show |= (tmask >> c & 1) && (c0 == palette[c] || c0 == palette[c + 8]);
    return show;
}
static void place_background(void) {   /* after drawing the frame */
    int ax = game_bg_area[0] + BORDER, ay = game_bg_area[1] + BORDER, aw = game_bg_area[2], ah = game_bg_area[3];
    int qx0 = game_bg_paper[0] + BORDER, qy0 = game_bg_paper[1] + BORDER;   /* the paper part, in frame pixels */
    int qx1 = qx0 + game_bg_paper[2], qy1 = qy0 + game_bg_paper[3];
    int sw = game_bg_size[0], sh = game_bg_size[1], cur = bg_on ? game_background() : -1, tx, ty;
    int hires = gl_ok && video_background_hires(), tmask, cx0, cy0, cx1, cy1, npatch = 0, cells;
    int plain_x = -1, plain_y = -1;   /* the last pixel that showed the picture's own part (not a hole's from) */
    static uint8_t plain[24][32];   /* empty_cells: the cells of one transparent colour this frame */
    const Background *b;
    static VideoPatch patch[VIDEO_PATCHES];   /* [[backgrounds.hole]] from, for video.c */
    static uint8_t dith[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];   /* [[backgrounds.dither]]: which one, 0 none */
    static int dith_dx[256], dith_dy[256];   /* each one's place in the picture this frame */
    int dither = 0;
    static VideoSpark spark[VIDEO_SPARKS];
    static uint8_t lit[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];   /* sparks put in the frame here: where it shows the picture */
    int nspark;
    float dx, rc = (float)cos(bg_turn), rs = (float)sin(bg_turn);
    float pixel = hires ? 4.0f : 1.0f;   /* the discs' pictures: for about four pixels of the window a Spectrum pixel */
    bg_view.img = NULL;
    DiscPicture *work = NULL;
    for (int i = 0; i < DISCS && bg_on; i++)   /* the next rows of one picture, a millisecond or two: the coarser first */
        if (disc_pic[i].size && (!work || disc_pic[i].size < work->size)) work = &disc_pic[i];
    if (work) disc_rows(work, work->size > 256 ? 4 : 16);
    if (cur < 0 || cur >= MAXBG || !bg_get(cur)) {
        bg_last = -1;
        for (int i = 0; i < SW * SH; i++) pix[i] |= 0xFF000000;   /* paper marks off */
        return;
    }
    b = &bgs[cur];
    tmask = game_bg_transparent();
    game_bg_scroll(&tx, &ty);
    tx = (tx % sw + sw) % sw;
    if (game_bg_wrap_y) ty = (ty % sh + sh) % sh;
    else {
        ty = ty > sh - ah ? sh - ah : ty;
        if (ty < 0) ty = 0;
    }
    if (cur != bg_last || !game_bg_glide) { bg_x = (float)tx; bg_y = (float)ty; bg_last = cur; }
    dx = tx - bg_x;   /* the short way round */
    if (dx > sw / 2) dx -= sw; else if (dx < -sw / 2) dx += sw;
    bg_x += dx * 0.12f;   /* most of the way in half a second */
    bg_y += (ty - bg_y) * 0.12f;
    if (bg_x < 0) bg_x += sw; else if (bg_x >= sw) bg_x -= sw;
    nspark = sky_sparks(b, cur, spark);
    if (nspark && !hires) memset(lit, 0, sizeof lit);
    /* the area as the frame has it: with a smaller border, part of it may be outside */
    cx0 = ax > 0 ? ax : 0;
    cy0 = ay > 0 ? ay : 0;
    cx1 = ax + aw < SW ? ax + aw : SW;
    cy1 = ay + ah < SH ? ay + ah : SH;
    if (game_bg_fill) {   /* only what the area's top and sides reach through such pixels: what an outline closes,
                             or one with the floor (Pyjamarama's glass door, open at the bottom), stays */
        static uint8_t reach[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];
        static uint8_t m[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];   /* 1 shows it, 2 a wall, 4 passable */
        static int queue[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];
        int n = 0, r = (game_bg_fill_gap + 1) / 2, pass = r ? 4 : 1, top = cy0;
        memset(reach, 0, SW * SH);
        if (game_bg_fill_top + BORDER > cy0) {   /* above it (a panel) everything shows it */
            cy0 = game_bg_fill_top + BORDER;
            memset(reach, 1, SW * cy0);
        }
        for (int y = cy0; y < cy1; y++)
            for (int x = cx0; x < cx1; x++) {
                int ink, hy;
                m[y * SW + x] = (uint8_t)bg_shows(x, y, qx0, qy0, qx1, qy1, tmask);
                if (!m[y * SW + x] && game_bg_hole(x - BORDER, y - BORDER, &ink, &hy) == 4) {   /* through: it passes these
                    inks' pixels (TID's palm fronds, which close the gap under two crowns), still drawn */
                    uint32_t c0 = pix[y * SW + x] | 0xFF000000;
                    for (int c = 0; c < 8; c++)
                        if ((ink >> c & 1) && (c0 == palette[c] || c0 == palette[c + 8])) m[y * SW + x] = 1;
                }
            }
        /* fill_gap: openings that narrow between the other pixels stop it (IK+'s fighters, whose outlines have
           gaps in some frames): it floods what has no wall within r, then grows r back; a wall is a pixel that
           does not show it with another such in its 3 x 3 (a lone one, a shadow's dot, is none) */
        for (int y = cy0; r && y < cy1; y++)
            for (int x = cx0; x < cx1; x++)
                for (int k = 0; k < 9 && !(m[y * SW + x] & 1); k++) {
                    int nx = x + k % 3 - 1, ny = y + k / 3 - 1;
                    if (k != 4 && nx >= cx0 && nx < cx1 && ny >= cy0 && ny < cy1 && !(m[ny * SW + nx] & 1)) { m[y * SW + x] |= 2; break; }
                }
        for (int y = cy0; r && y < cy1; y++)
            for (int x = cx0; x < cx1; x++) {
                int ok = m[y * SW + x] & 1;
                for (int dy = -r; ok && dy <= r; dy++)
                    for (int dx = -r; ok && dx <= r; dx++)
                        if (x + dx >= cx0 && x + dx < cx1 && y + dy >= cy0 && y + dy < cy1 && (m[(y + dy) * SW + x + dx] & 2)) ok = 0;
                if (ok) m[y * SW + x] |= 4;
            }
        for (int y = cy0; y < cy1; y++)
            for (int x = cx0; x < cx1; x++)
                if ((y == cy0 || x == cx0 || x == cx1 - 1) && (m[y * SW + x] & pass))
                    reach[y * SW + x] = 1, queue[n++] = y * SW + x;
        while (n) {
            int i = queue[--n], x = i % SW, y = i / SW;
            const int nx[4] = { x - 1, x + 1, x, x }, ny[4] = { y, y, y - 1, y + 1 };
            for (int k = 0; k < 4; k++)
                if (nx[k] >= cx0 && nx[k] < cx1 && ny[k] >= cy0 && ny[k] < cy1 && !reach[ny[k] * SW + nx[k]]
                    && (m[ny[k] * SW + nx[k]] & pass))
                    reach[ny[k] * SW + nx[k]] = 1, queue[n++] = ny[k] * SW + nx[k];
        }
        for (int y = cy0; r && y < cy1; y++)   /* grown back to the walls (2: not grown from again) */
            for (int x = cx0; x < cx1; x++)
                if (reach[y * SW + x] == 1)
                    for (int dy = -r; dy <= r; dy++)
                        for (int dx = -r; dx <= r; dx++) {
                            int nx = x + dx, ny = y + dy;
                            if (nx >= cx0 && nx < cx1 && ny >= cy0 && ny < cy1 && !reach[ny * SW + nx] && (m[ny * SW + nx] & 1))
                                reach[ny * SW + nx] = 2;
                        }
        cy0 = top;
        bg_reach = reach;
    } else
        bg_reach = NULL;
    if (game_bg_clear) {   /* clear = r: an opening of what shows it, r pixels all round (outside the area counts as showing) */
        static uint8_t s[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)], e[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];
        static uint8_t o[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];
        int r = game_bg_clear;
        for (int y = cy0; y < cy1; y++)
            for (int x = cx0; x < cx1; x++) s[y * SW + x] = (uint8_t)bg_shows(x, y, qx0, qy0, qx1, qy1, tmask);
        for (int y = cy0; y < cy1; y++)
            for (int x = cx0; x < cx1; x++) {
                int ok = s[y * SW + x];
                for (int dy = -r; ok && dy <= r; dy++)
                    for (int dx = -r; ok && dx <= r; dx++) {
                        int nx = x + dx, ny = y + dy;
                        if (nx >= cx0 && nx < cx1 && ny >= cy0 && ny < cy1 && !s[ny * SW + nx]) ok = 0;
                    }
                e[y * SW + x] = (uint8_t)ok;
            }
        for (int y = cy0; y < cy1; y++)
            for (int x = cx0; x < cx1; x++) {
                int ok = 0;
                for (int dy = -r; !ok && dy <= r; dy++)
                    for (int dx = -r; !ok && dx <= r; dx++) {
                        int nx = x + dx, ny = y + dy;
                        ok = nx >= cx0 && nx < cx1 && ny >= cy0 && ny < cy1 && e[ny * SW + nx];
                    }
                if (x < game_bg_clear_area[0] + BORDER || x >= game_bg_clear_area[0] + game_bg_clear_area[2] + BORDER
                    || y < game_bg_clear_area[1] + BORDER || y >= game_bg_clear_area[1] + game_bg_clear_area[3] + BORDER) ok = 1;
                o[y * SW + x] = (uint8_t)(ok && s[y * SW + x]);
            }
        bg_clear = o;
    } else
        bg_clear = NULL;
    if (game_bg_dither_n) {   /* each 4 x 4 window of one of the patterns (at any phase): its 16 pixels that pattern's */
        static uint8_t lut[65536], lph[65536], built;   /* the pattern of a 4 x 4 window, and its phase (sx | sy << 2) */
        static uint8_t dph[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];   /* each pixel's pattern offset (ox | oy << 2) */
        static uint8_t solid2[256][2];   /* pattern k has 2 x 2 squares of paper [0], of ink [1] */
        static uint8_t nib[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];
        int dx0 = game_bg_dither_area[0] + BORDER, dy0 = game_bg_dither_area[1] + BORDER;
        int dx1 = dx0 + game_bg_dither_area[2], dy1 = dy0 + game_bg_dither_area[3], r = game_bg_dither_grow;
        if (dx0 < cx0) dx0 = cx0;
        if (dy0 < cy0) dy0 = cy0;
        if (dx1 > cx1) dx1 = cx1;
        if (dy1 > cy1) dy1 = cy1;
        if (!built) {
            for (int k = 0; k < game_bg_dither_n && k < 255; k++)
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++) {
                        unsigned code = 0, pat = game_bg_dither_pat[k];
                        for (int yy = 0; yy < 4; yy++) {
                            unsigned row = pat >> (12 - 4 * ((yy + sy) & 3)) & 15;
                            row = ((row << sx) | (row >> (4 - sx))) & 15;   /* rotated sx columns */
                            code = code << 4 | row;
                        }
                        lut[code] = (uint8_t)(k + 1), lph[code] = (uint8_t)(sx | sy << 2);
                    }
            for (int k = 0; k < game_bg_dither_n && k < 255; k++)
                for (int yy = 0; yy < 4; yy++)
                    for (int xx = 0; xx < 4; xx++) {
                        unsigned p = game_bg_dither_pat[k];
#define PATBIT(p, x, y) ((p) >> (15 - 4 * ((y) & 3) - ((x) & 3)) & 1)
                        int c = PATBIT(p, xx, yy);
                        if (PATBIT(p, xx + 1, yy) == c && PATBIT(p, xx, yy + 1) == c && PATBIT(p, xx + 1, yy + 1) == c) solid2[k][c] = 1;
                    }
            built = 1;
        }
        dither = 1;
        for (int k = 0; k < game_bg_dither_n && k < 255; k++) game_bg_dither_from(k, &dith_dx[k], &dith_dy[k]);
        memset(dith, 0, sizeof dith);
        for (int y = dy0; y < dy1; y++)
            for (int x = dx0; x + 3 < dx1; x++) {
                int n = 0;
                for (int i = 0; i < 4; i++) n = n << 1 | ((pix[y * SW + x + i] >> 24) != 0xFE);
                nib[y * SW + x] = (uint8_t)n;
            }
        for (int y = dy0; y + 3 < dy1; y++)
            for (int x = dx0; x + 3 < dx1; x++) {
                int code = nib[y * SW + x] << 12 | nib[(y + 1) * SW + x] << 8 | nib[(y + 2) * SW + x] << 4 | nib[(y + 3) * SW + x];
                int k = lut[code], ph = lph[code];
                if (k) {   /* pixel (X, Y) of it is pattern row (Y + oy) & 3, column (X + ox) & 3 */
                    int o = ((ph & 3) - x) & 3 | (((ph >> 2) - y) & 3) << 2;
                    for (int i = 0; i < 16; i++) dith[(y + i / 4) * SW + x + i % 4] = (uint8_t)k, dph[(y + i / 4) * SW + x + i % 4] = (uint8_t)o;
                }
            }
        for (int g = 0; g < r; g++) {   /* the edges, a pixel a round: not the open ground (clear) */
            for (int y = dy0; y < dy1; y++)
                for (int x = dx0; x < dx1; x++) {
                    int at = y * SW + x;
                    if (dith[at] || (bg_clear && bg_clear[at])) continue;
                    for (int k = 0; k < 4; k++) {
                        int nx = x + (k == 0) - (k == 1), ny = y + (k == 2) - (k == 3);
                        int n = ny * SW + nx, kk, o;
                        if (nx < dx0 || nx >= dx1 || ny < dy0 || ny >= dy1 || !dith[n] || (dith[n] & 0x80)) continue;
                        kk = dith[n] - 1, o = dph[n];   /* only a pixel that goes on with the face's own dots: a figure
                                                           standing on it (its mask, its ink) stops the edge (Ant Attack) */
                        int c = (pix[at] >> 24) != 0xFE, sq = 0;
                        if ((int)PATBIT(game_bg_dither_pat[kk], x + (o & 3), y + (o >> 2)) != c) continue;
                        for (int q = 0; q < 4 && !sq && !solid2[kk][c]; q++) {   /* a square of one colour the face never has:
                                                                                     a figure's ink (or mask) on it */
                            int sx = x - (q & 1), sy = y - (q >> 1);
                            sq = sx >= dx0 && sx + 1 < dx1 && sy >= dy0 && sy + 1 < dy1
                                 && ((pix[sy * SW + sx] >> 24) != 0xFE) == c && ((pix[sy * SW + sx + 1] >> 24) != 0xFE) == c
                                 && ((pix[(sy + 1) * SW + sx] >> 24) != 0xFE) == c && ((pix[(sy + 1) * SW + sx + 1] >> 24) != 0xFE) == c;
                        }
                        if (sq) continue;
                        dith[at] = (uint8_t)(dith[n] | 0x80), dph[at] = (uint8_t)o;   /* taken this round: not grown from in it */
                        break;
                    }
                }
            for (int y = dy0; y < dy1; y++)
                for (int x = dx0; x < dx1; x++) dith[y * SW + x] &= 0x7F;
        }
        for (int y = dy0 + 1; y + 1 < dy1; y++)   /* a speck of ink by a face (1 to 3 pixels: a block's corner where its
                                                     faces meet): the face's; a figure is more, its legs part of it */
            for (int x = dx0 + 1; x + 1 < dx1; x++) {
                int at = y * SW + x, comp[4], nc = 1, from = -1;
                if (dith[at] || (pix[at] >> 24) == 0xFE) continue;
                comp[0] = at;
                for (int i = 0; i < nc && nc <= 3; i++)
                    for (int k = 0; k < 9 && nc <= 3; k++) {
                        int n = comp[i] + (k / 3 - 1) * SW + k % 3 - 1, seen = 0, nx = n % SW, ny = n / SW;
                        if (nx < dx0 || nx >= dx1 || ny < dy0 || ny >= dy1) { nc = 4; break; }   /* at the area's edge: leave */
                        if (dith[n]) { from = n; continue; }
                        if ((pix[n] >> 24) == 0xFE) continue;
                        for (int j = 0; j < nc; j++) seen |= comp[j] == n;
                        if (!seen) comp[nc++] = n;
                    }
                if (nc <= 3 && from >= 0)
                    for (int j = 0; j < nc; j++) dith[comp[j]] = dith[from], dph[comp[j]] = dph[from];
            }
        for (int g = 0; game_bg_dither_ink >= 0 && g < 4; g++) {   /* dither_ink: the dots cut short by a figure or by the
                                                                      area's edge (and the paper between them) join the face by them */
            uint32_t dot = palette[game_bg_dither_ink & 7] & 0xFFFFFF, dot2 = palette[(game_bg_dither_ink & 7) + 8] & 0xFFFFFF;
            for (int y = dy0; y < dy1; y++)
                for (int x = dx0; x < dx1; x++) {
                    int at = y * SW + x, n = -1, no = 0;
#define DOTS(i) ((pix[i] >> 24) != 0xFE && ((pix[i] & 0xFFFFFF) == dot || (pix[i] & 0xFFFFFF) == dot2))
                    int ink = DOTS(at);
                    if (dith[at] || (!ink && (pix[at] >> 24) != 0xFE) || (!ink && bg_clear && bg_clear[at])) continue;
                    for (int k = 0; k < 9 && !no; k++) {
                        int dx = k % 3 - 1, dy = k / 3 - 1, nx = x + dx, ny = y + dy, i = ny * SW + nx;
                        if (nx < dx0 || nx >= dx1 || ny < dy0 || ny >= dy1) continue;
                        if (dith[i] && !(dith[i] & 0x80) && (dx == 0 || dy == 0 || (ink && n < 0))) n = i;   /* a dot: by a corner too */
                        no = !ink && (pix[i] >> 24) != 0xFE && !DOTS(i);   /* paper by a figure: its own */
                    }
                    for (int q = 0; q < 4 && ink && !no; q++) {   /* a square of the colour: a figure's (a shadow), no dots */
                        int i = (y - (q >> 1)) * SW + x - (q & 1);
                        no = x - (q & 1) >= dx0 && x - (q & 1) + 1 < dx1 && y - (q >> 1) >= dy0 && y - (q >> 1) + 1 < dy1
                             && DOTS(i) && DOTS(i + 1) && DOTS(i + SW) && DOTS(i + SW + 1);
                    }
#undef DOTS
                    if (n >= 0 && !no) dith[at] = (uint8_t)(dith[n] | 0x80), dph[at] = dph[n];
                    else if (ink && !no && g == 3) dith[at] = 0x80 | 0x7F;   /* no face by it (the tip of a block at the edge): the ground */
                }
            for (int y = dy0; y < dy1; y++)
                for (int x = dx0; x < dx1; x++) dith[y * SW + x] &= 0x7F;
        }
    }
    static uint8_t edgec[(256 + 2 * BORDER_MAX) * (192 + 2 * BORDER_MAX)];
    int edged = game_bg_edge[2] > 0;
    if (edged) {   /* paper with ink among its 8 neighbours */
        int ex0 = game_bg_edge[0] + BORDER, ey0 = game_bg_edge[1] + BORDER, ex1 = ex0 + game_bg_edge[2], ey1 = ey0 + game_bg_edge[3];
        memset(edgec, 0, sizeof edgec);
        for (int y = ey0 > 1 ? ey0 : 1; y < ey1 && y < SH - 1; y++)
            for (int x = ex0 > 1 ? ex0 : 1; x < ex1 && x < SW - 1; x++) {
                int at = y * SW + x, n = 0;
                if ((pix[at] >> 24) != 0xFE) continue;
                for (int k = 0; k < 9 && !n; k++) n = k != 4 && (pix[at + (k / 3 - 1) * SW + k % 3 - 1] >> 24) != 0xFE;
                edgec[at] = (uint8_t)n;
            }
    }
    static uint8_t textc[24][32];
    int text = game_bg_text[2] > 0;
    if (text) {   /* the font's characters (not the space) and the spaces between two on a row */
        int font = (mem[0x5C36] | mem[0x5C37] << 8) + 256;
        memset(textc, 0, sizeof textc);
        for (int cy = game_bg_text[1] >> 3; cy < (game_bg_text[1] + game_bg_text[3]) >> 3 && cy < 24; cy++)
            for (int cx = game_bg_text[0] >> 3, last = -1; cx < (game_bg_text[0] + game_bg_text[2]) >> 3 && cx < 32; cx++) {
                uint8_t b[8];
                int any = 0, is = 0;
                for (int r = 0; r < 8; r++) {
                    const uint32_t *q = &pix[(BORDER + cy * 8 + r) * SW + BORDER + cx * 8];
                    int v = 0;
                    for (int i = 0; i < 8; i++) v = v << 1 | ((q[i] >> 24) != 0xFE);
                    b[r] = (uint8_t)v, any |= v;
                }
                if (!any) continue;   /* a space: only between two characters */
                for (int ch = 1; ch < 96 && !is; ch++) is = !memcmp(b, &mem[(font + ch * 8) & 0xFFFF], 8);
                if (is) {
                    for (int k = last + 1; last >= 0 && k <= cx; k++) textc[cy][k] = 1;
                    textc[cy][cx] = 1, last = cx;
                } else last = -1;   /* something else between: not one message */
            }
    }
    if ((cells = game_bg_empty_cells()))   /* empty_cells: only a cell of one colour, ink or paper (nothing drawn in it:
                                              Saboteur II fills its tunnels' rock with black ink), of a transparent one */
        for (int cy = 0; cy < 24; cy++)
            for (int cx = 0; cx < 32; cx++) {
                const uint32_t *q = &pix[(BORDER + cy * 8) * SW + BORDER + cx * 8];
                uint32_t c0 = q[0] | 0xFF000000;
                int one = 1, t = 0;
                for (int r = 0; r < 8 && one; r++)
                    for (int c = 0; c < 8 && one; c++)
                        one = (q[r * SW + c] | 0xFF000000) == c0;
                for (int c = 0, m = cy * 8 >= game_bg_panel[0] ? game_bg_panel[1] : tmask; one && c < 8; c++)
                    t |= (m >> c & 1) && (c0 == palette[c] || c0 == palette[c + 8]);
                plain[cy][cx] = (uint8_t)(one && t);
            }
    for (int y = cy0; y < cy1; y++)
        for (int x = cx0; x < cx1; x++) {
            uint32_t *p = &pix[y * SW + x];
            int in_border = x < BORDER || x >= BORDER + 256 || y < BORDER || y >= BORDER + 192;
            int fill = 0;
            if (game_bg_lines && !in_border && (*p >> 24) != 0xFE) {   /* a line's pixel, still ink: its colour dimmed */
                int sx = x - BORDER, sy = y - BORDER;
                if (bg_line[((sy & 0xC0) << 5 | (sy & 7) << 8 | (sy & 0x38) << 2) + (sx >> 3)] & (0x80 >> (sx & 7))) {
                    uint32_t o = *p, k = (uint32_t)game_bg_line_dim;
                    *p = 0xFF000000 | ((o >> 16 & 255) * k / 100) << 16 | ((o >> 8 & 255) * k / 100) << 8 | (o & 255) * k / 100;
                }
            }
            if (solid_any && !in_border) {
                int sx = x - BORDER, sy = y - BORDER, at = sx >> 3, bit = 0x80 >> (sx & 7), ink = (*p >> 24) != 0xFE;
                int under = solid_now.under[sy][at] & bit;
                uint8_t a = mem[0x5800 + (sy >> 3) * 32 + at];
                if (solid_now.in[sy][at] & bit) {   /* inside a solid shape: its lines, the letters and its paper */
                    if (under) ink = solid_now.xored[sy] ? !ink : ink && (solid_now.line[sy][at] & bit);
                    if (under != (solid_now.behind[sy][at] & bit)) ink = 1;
                    *p = 0xFF000000 | palette[ink ? (a & 7) | (a >> 3 & 8) : a >> 3 & 15];
                    continue;
                }
                fill = solid_now.fill[sy][at] & bit;
                if (fill && !ink) continue;   /* a letter or a line on it: the paper stays */
            }
            int show = fill ? 1 : cells ? !in_border && x >= qx0 && x < qx1 && y >= qy0 && y < qy1
                                   && plain[(y - BORDER) >> 3][(x - BORDER) >> 3]
                             : bg_shows(x, y, qx0, qy0, qx1, qy1, tmask), hx = 0, hy = 0;
            int hole = show && !in_border ? game_bg_hole(x - BORDER, y - BORDER, &hx, &hy) : 0;
            if (show && bg_reach && !bg_reach[y * SW + x] && hole != 3 && hole != 2) show = 0;   /* 3 and 2 (from): show anyway */
            if (show && bg_clear && !bg_clear[y * SW + x] && hole != 3 && hole != 2) show = 0;
            int tc = text && !in_border && textc[(y - BORDER) >> 3][(x - BORDER) >> 3];
            if (tc) show = 0;   /* a message's cell: its own paper */
            if (edged && edgec[y * SW + x]) show = 0;   /* paper by ink: the outline */
            if (dither && dith[y * SW + x] && !in_border && !tc) {   /* a face of the dots: its own picture */
                int k = dith[y * SW + x] - 1;
                show = 1, hole = 2, hx = dith_dx[k], hy = dith_dy[k];
            }
            if (show) {
                int u = ((int)(bg_x + 0.5f) + x - ax) % sw, v = (int)(bg_y + 0.5f) + y - ay;
                if (game_bg_moves) {   /* turned round the area's centre (rx, ry from it), wrapping both ways */
                    float rx = x - ax - aw * 0.5f, ry = y - ay - ah * 0.5f;
                    u = (int)floor(bg_cx + rc * rx - rs * ry);
                    v = (int)floor(bg_cy + rs * rx + rc * ry);
                    u = (u % sw + sw) % sw;
                    v = (v % sh + sh) % sh;
                } else if (game_bg_wrap_y) v = (v % sh + sh) % sh;
                if (hole == 1) continue;   /* the paper stays, opaque */
                if (hole == 2) {           /* the picture's part hx, hy away */
                    u = ((u + hx) % sw + sw) % sw;
                    v += hy;
                    if (hires) {   /* the row's last patch goes on over what the frame covers between (ink, paper that
                                      stays): only a pixel of the picture's own part there starts another (TID's sand:
                                      its dots made thousands of patches, past VIDEO_PATCHES) */
                        VideoPatch *q = npatch ? &patch[npatch - 1] : NULL;
                        if (q && q->y == y && q->dx == hx && q->dy == hy && !(plain_y == y && plain_x >= q->x + q->w))
                            q->w = (short)(x - q->x + 1);
                        else if (npatch < VIDEO_PATCHES) patch[npatch++] = (VideoPatch){ (short)x, (short)y, 1, (short)hx, (short)hy };
                    }
                } else plain_x = x, plain_y = y;
                *p = hires ? 0 : b->small[(v < 0 ? 0 : v < sh ? v : sh - 1) * sw + u];   /* 0: video.c draws it behind */
                if (nspark && !hires) lit[y * SW + x] = 1;
                for (int i = 0; i < disc_now_n && !hires; i++) {
                    const Disc *d = &disc_now[i];
                    int k = disc_level(d, 1), n = DISC_SIZE >> k, du, dv;
                    float rx = (float)(x - BORDER - d->x), ry = (float)(y - BORDER - d->y), s = disc_scale(d);
                    du = (int)floor((.5f + (rc * rx - rs * ry) * s) * n);
                    dv = (int)floor((.5f + (rs * rx + rc * ry) * s) * n);
                    if (du >= 0 && du < n && dv >= 0 && dv < n) {   /* over what is there (premultiplied) */
                        uint32_t c = disc_pic[d->n].level[k][dv * n + du], a = 255 - (c >> 24), o = *p;
                        *p = 0xFF000000 | (c & 0xFFFFFF) + (((o >> 16 & 255) * a / 255) << 16 | ((o >> 8 & 255) * a / 255) << 8 | (o & 255) * a / 255);
                    }
                }
            }
        }
    for (int i = 0; i < nspark && !hires; i++) {   /* as video.c's soft points, a Spectrum pixel at a time */
        const VideoSpark *k = &spark[i];
        const unsigned char *t = video_tint[k->tint];
        float r = k->r < 1 ? 1 : k->r;
        int ix = (int)k->x, iy = (int)k->y, n = (int)r;
        for (int y = iy - n; y <= iy + n; y++)
            for (int x = ix - n; x <= ix + n; x++) {
                float ddx = (x - ix) / r, ddy = (y - iy) / r, d = ddx * ddx + ddy * ddy;
                int at = y * SW + x, c = (int)((1 - d) * (1 - d) * k->light * 220);
                if (d >= 1 || x < cx0 || x >= cx1 || y < cy0 || y >= cy1 || !lit[at]) continue;
                if (k->tint == VIDEO_DARK) {
                    uint32_t o = pix[at], m = (uint32_t)(c > 255 ? 255 : c), q = 255 - m;
                    pix[at] = 0xFF000000 | ((o >> 16 & 255) * q + t[0] * m) / 255 << 16 | ((o >> 8 & 255) * q + t[1] * m) / 255 << 8 | ((o & 255) * q + t[2] * m) / 255;
                    continue;
                }
                uint32_t o = pix[at], cr = (o >> 16 & 255) + c * t[0] / 255, cg = (o >> 8 & 255) + c * t[1] / 255, cb = (o & 255) + c * t[2] / 255;
                pix[at] = 0xFF000000 | (cr > 255 ? 255 : cr) << 16 | (cg > 255 ? 255 : cg) << 8 | (cb > 255 ? 255 : cb);
            }
    }
    for (int i = 0; i < SW * SH; i++)
        if ((pix[i] >> 24) == 0xFE) pix[i] |= 0xFF000000;   /* the rest of the paper: opaque again */
    if (hires && cx1 > cx0 && cy1 > cy0) {
        bg_view = (VideoBackground){ b->img, b->w, b->h, sw > aw, (bg_x + cx0 - ax) / sw, (bg_y + cy0 - ay) / sh,
                                     (bg_x + cx1 - ax) / sw, (bg_y + cy1 - ay) / sh, cx0, cy0, cx1 - cx0, cy1 - cy0 };
        bg_view.stamp = bg_stamp[cur];   /* the same address may hold another picture now */
        bg_view.wrap_y = game_bg_wrap_y;
        if (game_bg_moves) {   /* the window's corners turned: bottom left, bottom right, top left, top right */
            const int px[4] = { cx0, cx1, cx0, cx1 }, py[4] = { cy1, cy1, cy0, cy0 };
            bg_view.turned = 1;
            bg_view.wrap_x = 1;
            for (int k = 0; k < 4; k++) {
                float rx = px[k] - ax - aw * 0.5f, ry = py[k] - ay - ah * 0.5f;
                bg_view.uv[2 * k] = (bg_cx + rc * rx - rs * ry) / sw;
                bg_view.uv[2 * k + 1] = (bg_cy + rs * rx + rc * ry) / sh;
            }
        }
        for (int i = 0; i < disc_now_n; i++) {   /* each disc's picture over the same window, turned as the sky is */
            const Disc *d = &disc_now[i];
            const int px[4] = { cx0, cx1, cx0, cx1 }, py[4] = { cy1, cy1, cy0, cy0 };
            VideoDisc *o = &bg_view.disc[i];
            float s = disc_scale(d);
            int k = disc_level(d, pixel);
            o->img = disc_pic[d->n].level[k];
            o->size = DISC_SIZE >> k;
            o->stamp = disc_pic[d->n].stamp * DISCS + d->n;
            for (int c = 0; c < 4; c++) {
                float rx = px[c] - BORDER - d->x - .5f, ry = py[c] - BORDER - d->y - .5f;
                o->uv[2 * c] = .5f + (rc * rx - rs * ry) * s;
                o->uv[2 * c + 1] = .5f + (rs * rx + rc * ry) * s;
            }
        }
        bg_view.discs = disc_now_n;
        bg_view.sparks = nspark;
        memcpy(bg_view.spark, spark, nspark * sizeof *spark);
        bg_view.patches = npatch;
        memcpy(bg_view.patch, patch, npatch * sizeof *patch);
    }
}

/* ---- Esc: the menu; F1: the game's keys and the controller; both over the paused game ----
 * Written into the frame with the ROM font, so they go through the shaders like the game. */
static int help_on, menu_on, menu_sel;
static int help_dry;   /* help_text only counts the rows it needs */
#define FW 7   /* a letter: the ROM's 8x8 less its blank first row and its blank column (the user: smaller, more rows) */
static void text_at(int x, int y, const char *s, int n, uint32_t colour) {   /* n characters from pixel x, y */
    for (int i = 0; i < n; i++) {
        const uint8_t *g = mem + 0x3D00 + ((s[i] < 32 || s[i] > 126 ? '?' : s[i]) - 32) * 8 + 1;
        uint32_t *p = pix + y * SW + x + i * FW;
        int left = 1;   /* the first column is blank, but T, Y and _ start there (their last is blank) */
        for (int r = 0; r < FW; r++) if (g[r] & 0x80) left = 0;
        for (int r = 0; r < FW; r++, p += SW)
            for (int b = 0; b < FW; b++)
                if (g[r] & (0x80 >> (b + left))) p[b] = colour;
    }
}
static void help_line(int *row, const char *s, uint32_t colour) {   /* the frame's width, wrapped at spaces */
    int cols = (SW - 8) / FW;
    for (int indent = 0; *s && (help_dry || *row < SH / 8); indent = 2, ++*row) {
        int n = (int)strlen(s), max = cols - indent;
        if (n > max) {
            for (n = max; n > 0 && s[n] != ' '; n--) {}
            if (!n) n = max;
        }
        if (!help_dry) text_at(4 + indent * FW, *row * 8, s, n, colour);
        for (s += n; *s == ' '; s++) {}
    }
}
static int help_text(int gap) {   /* gap 1: a blank row between sections; returns the next row */
    const uint32_t head = palette[13], text = palette[15];
    char pc[256];
    int row = gap;
    help_line(&row, game_title, palette[14]);
    row += gap;
    help_line(&row, "GAME", head);
    for (const char *const *s = game_help_keys; *s; s++) help_line(&row, *s, text);
    row += gap;
    help_line(&row, "CONTROLLER", head);
    for (const char *const *s = game_help_pad; *s; s++) help_line(&row, *s, text);
    help_line(&row, game_clash ? "BACK+START: menu  Right stick: shader  R3: colour fix"
                               : "BACK+START: menu  Right stick: shader", text);
    row += gap;
    help_line(&row, "PC", head);
    help_line(&row, "Shift: CAPS SHIFT  left Ctrl: SYMBOL SHIFT", text);
    sprintf(pc, "Esc menu  F1 keys  F2, Shift+F2 shader  F5 reload shaders  %s%sF6 border  %sF8 save state  F9 load state  "
                "F11 or Alt+Enter full screen  Pause",
            game_clash ? "F3 colour fix  " : "", game_backgrounds ? "F4 background  " : "",
            game_audio && game_bank_len ? "F7 sound: beeper, synth or AY  " : game_audio ? "F7 sound: beeper or synth  "
            : game_bank_len ? "F7 sound: beeper or AY  " : "");
    help_line(&row, pc, text);
    return row;
}
/* [pad.lt], [[pad.type]] and the keyboard on the screen (pad_lt, pad_type below), on black bands: the commands while the
 * left trigger is held, half above and half below (in the border, when there is one); a row of keys to choose from, above;
 * the Spectrum's 40 keys, below */
#define LT_SHOW 12   /* frames the trigger is held before its list comes up */
static int lt_frames, pad_used, type_set, type_at, type_show;
static void pad_band(int row, int rows) {   /* black; with no border, over the game: see-through (the user, 2026-12-16) */
    for (int i = row * 8 * SW; i < (row + rows) * 8 * SW; i++) {
        const uint32_t c = pix[i];   /* premultiplied: where the [backgrounds] picture shows through (alpha 0) it is darkened too */
        pix[i] = border_px ? 0xFF000000
               : ((c >> 24) * 2 / 5 + 153) << 24 | (c >> 16 & 255) * 2 / 5 << 16 | (c >> 8 & 255) * 2 / 5 << 8 | (c & 255) * 2 / 5;
    }
}
static void pad_text(int x, int y, const char *s, int n, uint32_t colour) {   /* on a band: with a black edge where the game shows through */
    if (!border_px)
        for (int d = 0; d < 9; d++) text_at(x + d % 3 - 1, y + d / 3 - 1, s, n, 0xFF000000);
    text_at(x, y, s, n, colour);
}
int pad_asked;   /* z80.h */
static int kb_top;   /* with no border: above, the game writes at the bottom ([[pad.type]] top) */
static int kb_on, kb_back, kb_row = 2, kb_col = 4, kb_shift;   /* opened by the player; BACK pressed; the key under the cursor; CAPS 1, SYMBOL SHIFT 2 waiting for the next key */
static int kb_shown(void) { return kb_on || (type_show && game_pad_type[type_set - 1].keys[0] == '*'); }
static const char kb_keys[4][11] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL\1", "\2ZXCVBNM\3\4" };   /* 1 ENTER, 2 CAPS SHIFT, 3 SYMBOL SHIFT, 4 SPACE */
static int kb_code(int r, int c) { return c < 5 ? (3 - r) * 8 + c : (4 + r) * 8 + 9 - c; }   /* keyrow's */
static void draw_kb(void) {
    static const char names[4][4] = { "ENT", "CAP", "SYM", "SPC" };
    const char *hint = type_show && strchr(game_pad_type[type_set - 1].keys, '~') ? "X enter Y space BACK close" : "X enter B delete Y space BACK close";
    const int over = !border_px && kb_top, y0 = over ? 0 : SH - 32, w = 24;
    pad_band(y0 / 8, 4);
    pad_band(over ? 4 : 0, 1);
    pad_text((SW - (int)strlen(hint) * FW) / 2, over ? 33 : 1, hint, (int)strlen(hint), palette[7]);
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 10; c++) {
            const char *s = kb_keys[r] + c;
            int n = *s < 8 ? 3 : 1, x = (SW - 10 * w) / 2 + c * w + (w - n * FW) / 2, y = y0 + r * 8 + 1, at = r == kb_row && c == kb_col;
            int down = (*s == 2 && kb_shift & 1) || (*s == 3 && kb_shift & 2);
            if (at || down)
                for (int j = y - 1; j < y + FW; j++) for (int k = -1; k <= n * FW; k++) pix[j * SW + x + k] = palette[at ? 14 : 13];
            if (at || down) text_at(x, y, n == 3 ? names[*s - 1] : s, n, 0xFF000000);
            else pad_text(x, y, n == 3 ? names[*s - 1] : s, n, palette[15]);
        }
}
static void draw_lt(void) {
    int n = 0, top;
    while (game_pad_lt_help[n]) n++;
    top = (n + 1) / 2;
    pad_band(0, top);
    pad_band(SH / 8 - (n - top), n - top);
    for (int i = 0; i < n; i++)
        pad_text(4, (i < top ? i : SH / 8 - n + i) * 8 + 1, game_pad_lt_help[i], (int)strlen(game_pad_lt_help[i]), palette[15]);
}
static void draw_type(void) {
    const PadType *t = &game_pad_type[type_set - 1];
    char hint[40];
    int n = (int)strcspn(t->keys, "~^"), x = (SW - (2 * n - 1) * FW) / 2, y0 = SH > 192 ? 9 : 1;
    sprintf(hint, "A type X enter%s%s", strchr(t->keys, '~') ? "" : " B delete", t->leave >= 0 ? " BACK leave" : "");
    pad_band(0, SH > 192 ? 4 : 2);
    for (int i = 0; i < n; i++) {
        if (i == type_at)
            for (int y = y0 - 1; y < y0 + FW; y++) for (int k = -1; k < FW; k++) pix[y * SW + x + i * 2 * FW + k] = palette[14];
        if (i == type_at) text_at(x + i * 2 * FW, y0, t->keys + i, 1, 0xFF000000);
        else pad_text(x + i * 2 * FW, y0, t->keys + i, 1, palette[15]);
    }
    pad_text((SW - (int)strlen(hint) * FW) / 2, y0 + 8, hint, (int)strlen(hint), palette[7]);
}
static void draw_help(void) {
    int rows = SH / 8, gap, row;
    for (int i = 0; i < SW * SH; i++) pix[i] = 0xFF000000 | (pix[i] >> 3 & 0x1F1F1F);   /* the game, faint */
    help_dry = 1;
    gap = help_text(1) <= rows - 2;   /* without the border (None) the blank rows go */
    help_dry = 0;
    help_text(gap);
    row = rows - 1 - gap;
    help_line(&row, menu_on ? "Esc or B: back to the menu" : "F1, Esc or B: back to the game", palette[7]);
}
/* three pages: the menu; the cheats ([[cheat]]), which its Cheats item opens; the shaders, which Enter on its Shader
 * item or Shift+F2 opens (the user: as the menu, not a Windows window) */
#define MAX_SHADE 64   /* shaders listed (F2 goes through any number) */
#define MAX_CHEAT 16   /* [[cheat]]s a game may have (recomp.py's MAX_CHEAT) */
enum { M_RESUME, M_SAVE, M_LOAD, M_SHADER, M_CLASH, M_BG, M_MUSIC, M_STEREO, M_RUMBLE, M_BORDER, M_FULL, M_BEZEL, M_KEYS, M_KB, M_CHEATS, M_QUIT, M_BACK,
       M_CHEAT, M_SHADE = M_CHEAT + MAX_CHEAT, M_ITEMS = M_SHADE + MAX_SHADE };
static const char *const menu_names[M_ITEMS] = { "Back to the game", "Save state", "Load state", "Shader", "Colour fix", "Background", "Music",
                                                 "Stereo", "Rumble", "Border", "Full screen", "Bezel (full screen)",
                                                 "Keys and controller", "Keyboard on the screen", "Cheats", "Quit", "Back to the menu" };
/* the bezel (--bezel: the launcher's Bezel option, user 2026-12-06): the menu switches it while a game has one, and
 * zxrecomp.ini bezel=on/off tells the launcher (its sync_ini), as border and shader do */
static int bezel_loaded, bezel_on;
/* [rumble]: the controller shakes at the game's moments (the user, 2026-12-04: switched in the menu); on unless the
 * menu turned it off (zxrecomp.ini rumble=off). Test runs write each one to stderr instead (verify.py reads stdout) */
static int rumble_on = 1;
void rumble(int kind) {
    static const Uint16 power[4][2] = { { 0, 0 }, { 0xFFFF, 0xFFFF }, { 0x6000, 0xC000 }, { 0xD000, 0x5000 } };
    static const Uint32 ms[4] = { 0, 500, 150, 350 };   /* low and high motor; how long */
    static unsigned last[4];   /* the frame after the last one of each kind: one a few frames (a loop that runs it again) */
    if (kind < 1 || kind > 3 || (last[kind] && frame_no + 1 - last[kind] < 10)) return;
    last[kind] = frame_no + 1;
    if (test_frames) fprintf(stderr, "rumble %u %d\n", frame_no, kind);
    else if (rumble_on && pad) SDL_RumbleGamepad(pad, power[kind][0], power[kind][1], ms[kind]);
}
/* ---- save states (the user, 2026-12-11): the menu's Save state and Load state (left, right: the slot), F8 and F9; the
 * launcher starts a game from one (--load-state N). Slot N is "<exe name>.stateN" next to the exe, with .stateN.bmp, its
 * picture for the launcher: the registers, the RAM and the runtime's own (the colour fix's, the background's phase);
 * saved and loaded at a frame's end, in irq, where the code knows the address it goes on from */
#define STATE_SLOTS 4
static int state_slot = 1, state_plain;   /* plain: render without the menu and the toast (the slot's picture) */
int state_req;
static char toast[40];   /* a line over the game for a while: what a save or load did */
static unsigned toast_until;
static void toast_show(const char *s) { snprintf(toast, sizeof toast, "%s", s); toast_until = frame_no + 125; }
static int menu_page;     /* 0 the menu, 1 the cheats, 2 the shaders */
static int shade_orig, shade_key;   /* the shaders' page: the one in use when it opened; opened by Shift+F2 (back: the game) */
static int cheat_on[MAX_CHEAT];   /* [[cheat]]: switched in the menu, off at start; on, its pokes are written every frame */
static int cheat_count(void) { int n = 0; while (n < MAX_CHEAT && game_cheats[n]) n++; return n; }
static const char *menu_name(int i) {
    return i >= M_SHADE ? video_name(i - M_SHADE) : i >= M_CHEAT ? game_cheats[i - M_CHEAT]
         : i == M_BACK && menu_page == 2 && shade_key ? "Back to the game" : menu_names[i];
}
static void cheats_apply(int only) {   /* the pokes of the cheats on (only: that one's, on or off: the game's bytes back) */
    for (const unsigned short *p = game_cheat_pokes[0]; p[0] != 0xFFFF; p += 3)
        if (only < 0 ? cheat_on[p[0]] : p[0] == only) mem[p[1]] = cheat_on[p[0]] ? (uint8_t)p[2] : mem_init[p[1]];
}

/* [hiscore]: the game's record kept between sessions in its .hiscore next to the exe ("Alien 8.hiscore"; older builds:
 * hiscore.bin) (the user: the HI went back to
 * zero at every start). Put back once, before the game starts or at restore_at (after the game's own start-up clear,
 * Jetpac's); then written when it changes (at most once a second, and on leaving), never once a cheat has been on:
 * a record made with infinite lives is not one. Off in test runs (verify.py) unless --hiscore. */
static int hs_on, hs_test, hs_restored, hs_cheated;
static unsigned hs_written;
static uint8_t hs_last[256];
static int hiscore_len(void) {
    int n = 0;
    for (int i = 0; game_hiscore[i][1]; i++) n += game_hiscore[i][1];
    return n;
}
static void hiscore_bytes(uint8_t *buf, int to_mem) {   /* memory -> buf (to_mem: buf -> memory), in [hiscore] order */
    for (int i = 0, n = 0; game_hiscore[i][1]; n += game_hiscore[i][1], i++)
        for (int k = 0; k < game_hiscore[i][1]; k++) {
            uint16_t a = (uint16_t)(game_hiscore[i][0] + k);
            if (to_mem) mem[a] = buf[n + k];
            else buf[n + k] = mem[a];
        }
}
static void hiscore_path(char *path) {   /* next to the exe, named after it */
    video_own_file(".hiscore", "hiscore.bin", path);
}
void hiscore_restore(void) {
    char path[MAX_PATH];
    uint8_t buf[256];
    FILE *f;
    if (!hs_on || hs_restored) return;
    hs_restored = 1;
    hiscore_path(path);
    if ((f = fopen(path, "rb")) != NULL) {
        if (fread(buf, 1, sizeof buf, f) == (size_t)hiscore_len()) hiscore_bytes(buf, 1);   /* else another [hiscore]'s */
        fclose(f);
    }
    hiscore_bytes(hs_last, 0);
}
static void hiscore_write(void) {   /* the record if it changed: a new file renamed over the old one, never half written */
    char path[MAX_PATH], tmp[MAX_PATH];
    uint8_t now[256];
    int len = hiscore_len(), ok, any = 0;
    FILE *f;
    hiscore_bytes(now, 0);
    for (int i = 0; i < len; i++) any |= now[i];
    /* all zero is the game clearing it, never a record: Skool Daze blanks it for 4 s at each new game (the tune)
       and writes it back after; saved then and left in that time, the record was lost */
    if (!any || !memcmp(now, hs_last, (size_t)len)) return;
    hiscore_path(path);
    snprintf(tmp, MAX_PATH, "%.*s.tmp", MAX_PATH - 5, path);   /* the game's own: games side by side never share it */
    if ((f = fopen(tmp, "wb")) == NULL) return;
    ok = fwrite(now, 1, (size_t)len, f) == (size_t)len;
    if (fclose(f) == 0 && ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) {
        memcpy(hs_last, now, (size_t)len);
        hs_written = frame_no;
    }
}
static void hiscore_frame(void) {
    int cheat = 0;
    if (!hs_on || !hs_restored || hs_cheated) return;
    for (int i = 0; i < MAX_CHEAT; i++) cheat |= cheat_on[i];
    if (cheat || frame_no - hs_written >= 50) hiscore_write();   /* a cheat just on: the record made before it first */
    hs_cheated = cheat;
}
static void hiscore_flush(void) {   /* atexit: a record made in the last second */
    if (hs_on && hs_restored && !hs_cheated) hiscore_write();
}
static int menu_has(int i) {   /* the items this game has, on the page shown */
    if (menu_page == 2) return i == M_BACK || (i >= M_SHADE && video_name(i - M_SHADE) != NULL);
    if (menu_page) return i == M_BACK || (i >= M_CHEAT && i - M_CHEAT < cheat_count());
    return i == M_SHADER ? gl_ok : i == M_CLASH ? game_clash : i == M_BG ? game_backgrounds > 0 : i == M_MUSIC ? game_audio || game_bank_len
         : i == M_STEREO ? game_stereo : i == M_RUMBLE ? game_rumble : i == M_BEZEL ? bezel_loaded
         : i == M_KB ? pad != NULL : i == M_CHEATS ? cheat_count() > 0 : i < M_BACK;
}
static int full_screen(void) { return wnd && (SDL_GetWindowFlags(wnd) & SDL_WINDOW_FULLSCREEN); }
static const char *menu_value(int i) {
    static char slot[12];
    if (i == M_SAVE || i == M_LOAD) { snprintf(slot, sizeof slot, "slot %d", state_slot); return slot; }
    return i == M_SHADER ? video_shader() : i == M_CLASH ? (clash_on ? "fixed" : "original")
         : i == M_BG ? (bg_on ? "on" : "off") : i == M_MUSIC ? (ay_music ? "AY" : instr_names[instrument]) : i == M_STEREO ? (stereo ? "on" : "off") : i == M_RUMBLE ? (rumble_on ? "on" : "off")
         : i == M_BORDER ? border_name() : i == M_FULL ? (full_screen() ? "on" : "off") : i == M_BEZEL ? (bezel_on ? "on" : "off")
         : i >= M_SHADE ? (i - M_SHADE == video_index() ? "in use" : NULL)
         : i >= M_CHEAT ? (cheat_on[i - M_CHEAT] ? "on" : "off") : NULL;
}
static int menu_y[M_ITEMS], menu_vx[M_ITEMS];   /* where draw_menu put each item and its "<", for the mouse */
#define MCOLS ((SW - 10) / FW)   /* the menu's columns: the frame's width, border too (the user: less margin at the sides) */
static void draw_menu(void) {   /* MCOLS columns in the middle of the frame, items 9 pixels apart */
    const int w = MCOLS * FW, x0 = (SW - w) / 2, fit = (SH - 24) / 9;
    const char *keys = menu_page == 2 ? "Enter/A: choose   Esc/B: cancel" : "Enter/A: OK   Esc/B: back";
    const char *title = menu_page == 2 ? "Shader" : menu_page ? "Cheats" : game_title;
    int n = 0, at = 0, first = 0, k = 0, y, len = (int)strlen(title) < MCOLS ? (int)strlen(title) : MCOLS;
    for (int i = 0; i < M_ITEMS; i++)
        if (menu_has(i)) { if (i == menu_sel) at = n; n++; }
    if (n > fit) {   /* more than the frame holds (many shaders): the rows round the cursor */
        first = at - fit / 2 < 0 ? 0 : at - fit / 2 > n - fit ? n - fit : at - fit / 2;
        n = fit;
    }
    for (int i = 0; i < SW * SH; i++) pix[i] = 0xFF000000 | (pix[i] >> 3 & 0x1F1F1F);   /* the game, faint */
    y = (SH - n * 9 - 24) / 2;
    text_at((SW - len * FW) / 2, y, title, len, palette[14]);
    y += 14;
    for (int i = 0; i < M_ITEMS; i++) {
        const char *v;
        int name, sel = i == menu_sel;
        menu_y[i] = -100;
        menu_vx[i] = SW;
        if (!menu_has(i) || k++ < first || k > first + n) continue;
        name = (int)strlen(menu_name(i)) < MCOLS ? (int)strlen(menu_name(i)) : MCOLS;
        menu_y[i] = y;
        v = menu_value(i);
        if (sel)
            for (int r = y - 1; r < y + 8; r++)
                for (int x = x0 - 4; x < x0 + w + 4; x++) pix[r * SW + x] = palette[1];
        text_at(x0, y, menu_name(i), name, palette[sel ? 15 : 7]);
        if (v) {   /* on the right; < > round the one to change (not a shader: Enter takes it) */
            char val[64];   /* room is at most MCOLS (48 with the full border) less a column */
            int arrows = sel && i < M_SHADE, room = MCOLS - name - 1 - (arrows ? 4 : 0);
            len = room > 0 ? sprintf(val, arrows ? "< %.*s >" : "%.*s", room, v) : 0;
            text_at(x0 + w - len * FW, y, val, len, palette[sel ? 14 : 13]);
            if (arrows) menu_vx[i] = x0 + w - len * FW;
        }
        y += 9;
    }
    text_at((SW - (int)strlen(keys) * FW) / 2, y + 3, keys, (int)strlen(keys), palette[7]);
}
static int menu_hit(int fx, int fy) {   /* the item under frame pixel fx, fy (its bar); -1: none */
    int x0 = (SW - MCOLS * FW) / 2;
    for (int i = 0; i < M_ITEMS && fx >= x0 - 4 && fx < x0 + MCOLS * FW + 4; i++)
        if (fy >= menu_y[i] - 1 && fy < menu_y[i] + 8) return i;
    return -1;
}

/* ---- video ---- */
#define PAPER(c) ((c) & 0xFEFFFFFFu)   /* alpha 0xFE marks paper and border for place_background */
/* ink the colour of its paper cannot be seen on the Spectrum (Horace Goes Skiing leaves white on
   white sprites behind): paper for the background too */
#define INKP(c, p) ((c) == (p) ? PAPER(p) : (c))
static void render(void) {
    int flash = (frame_no >> 4) & 1, fix = clash_on && game_clash;
    int buffered = fix && clash_buffer && game_clash_buffer_when();
    for (int y = 0; y < SH; y++) {   /* the border as the frame had it, line by line (border_map) */
        const uint8_t *m = bmap[y - BORDER + 64];
        uint32_t *o = pix + y * SW;
        for (int x = 0; x < SW; x++) o[x] = PAPER(palette[m[(48 + x - BORDER) >> 3]]);
    }
    for (int y = 0; y < 192; y++) {
        const uint8_t *row = mem + 0x4000 + ((y & 0xC0) << 5) + ((y & 7) << 8) + ((y & 0x38) << 2);
        const uint8_t *att = mem + 0x5800 + (y >> 3) * 32;
        uint32_t *out = pix + (y + BORDER) * SW + BORDER;
        for (int x = 0; x < 32; x++) {
            uint8_t a = att[x], b = row[x];
            uint32_t ink = palette[(a & 7) | ((a >> 3) & 8)], paper = palette[((a >> 3) & 15)];
            if (buffered && (y >> 3) < game_clash_buffer[2] && !((a & 0x80) && flash)) {
                uint16_t off = (uint16_t)(row + x - (mem + 0x4000));   /* the copy has the display file's layout */
                uint8_t bg = mem[(uint16_t)(game_clash_buffer[0] + off)];
                uint32_t bg_ink = palette[ink_of(mem[(uint16_t)(game_clash_buffer[1] + (y >> 3) * 32 + x)])];
                const uint8_t *s = spr_shown + (off & 4095) * 8;
                /* a sprite colour the same as the cell's paper would hide the sprite (Willy, white,
                   in JSW's white bath): the cell's ink then, as the original */
                for (int i = 0; i < 8; i++)
                    *out++ = !(b & (0x80 >> i)) ? PAPER(paper)
                           : INKP((s[i] & SPR_COLOUR) && palette[s[i] & 15] != paper ? palette[s[i] & 15] : s[i] ? ink
                                  : (bg & (0x80 >> i)) ? bg_ink : ink, paper);
                continue;
            }
            if (fix) {
                const uint8_t *q = px + y * 256 + x * 8;
                uint32_t pap = palette[cell_paper[(y >> 3) * 32 + x]];
                /* a cell with its ink as its paper hides its pixels (Bruce Lee blacks out a room so): the
                   copied and drawn ones that carry their own colour too; with [clash] hide every one (Cookie
                   hides Charlie so as he appears; Saboteur II relies on the opposite) */
                int hid = (a & 7) == ((a >> 3) & 7);
                /* keep_bg: a lit pixel with no colour of its own takes the ink the fix last saw the cell given (the writes
                   ignore leaves out do not count: Chuckie Egg's ladders stay magenta in the cells it turns yellow or cyan) */
                uint8_t ci = cell_ink[(y >> 3) * 32 + x];
                uint32_t cink = game_clash_keep_bg && (ci & 0x80) ? palette[ci & 15] : ink;
                if ((a & 0x80) && flash) { for (int i = 0; i < 8; i++) *out++ = (b & (0x80 >> i)) ? pap : ink; continue; }
                if (game_clash_solid) {   /* sprite_xor sprites in front, whole: their own pixels, then their inside */
                    const uint8_t *id = px_id + y * 256 + x * 8, *cov = px_cov + y * 256 + x * 8;
                    int any = 0, rim = 0;
                    for (int i = 0; i < 8; i++) any |= id[i] | cov[i];
                    /* whole: the room's pixels of its colour that touch it go clear (not under its feet: the floor),
                       else on a solid thing of that colour nothing told it apart (Wally on the yellow worktop) */
                    for (int i = 0; game_clash_whole && b && i < 8; i++)
                        if (!id[i] && !cov[i] && (b & (0x80 >> i)) && (q[i] & PX_KNOWN) && (q[i] & 7) == (id_ink[game_clash_whole] & 7)
                            && ((x * 8 + i > 0 && cov[i - 1] == game_clash_whole) || (x * 8 + i < 255 && cov[i + 1] == game_clash_whole)
                                || (y < 191 && cov[i + 256] == game_clash_whole))) rim |= 0x80 >> i;
                    any |= rim;
                    if (any && !(hid && game_clash_hide)) {   /* hide: below, as the other pixels */
                        const uint8_t *base = px_base + y * 256 + x * 8;
                        for (int i = 0; i < 8; i++) {
                            int c = id_ink[id[i]] & 15, lit = b & (0x80 >> i);
                            /* a sprite the colour of what it is on, bright or not, would vanish (Pyjamarama's creatures
                               on the yellow cupboard): on that paper the cell's ink; where its XOR cleared pixels of
                               that colour they stay clear and inside it those pixels stay, as in the original; but for
                               [clash] whole, always whole (Wally on the banister's yellow posts) */
                            int same = cov[i] && cov[i] != game_clash_whole && lit && (q[i] & PX_KNOWN) && (q[i] & 7) == (id_ink[cov[i]] & 7);
                            *out++ = !id[i] ? ((cov[i] && !same) || (rim & (0x80 >> i)) ? pap
                                               : !lit ? PAPER(pap) : INKP((q[i] & PX_KNOWN) ? palette[q[i] & 15] : ink, pap))
                                   : (c & 7) == (cell_paper[(y >> 3) * 32 + x] & 7) ? INKP(ink, pap)
                                   : !lit && id[i] != game_clash_whole && (base[i] & PX_KNOWN) && (base[i] & 7) == (c & 7) ? pap
                                   : INKP(palette[c], pap);
                        }
                        continue;
                    }
                }
                const uint8_t *fid = px_id + y * 256 + x * 8, *fcov = px_cov + y * 256 + x * 8;
                for (int i = 0; i < 8; i++)
                    /* [clash] front: inside that sprite's cover only its own pixels (the id's bit: its XOR flipped them),
                       the rest paper, also the [backgrounds] picture */
                    *out++ = game_clash_front && (fcov[i] & game_clash_front) && !(hid && game_clash_hide)
                           ? ((fid[i] & game_clash_front) ? INKP(palette[id_ink[game_clash_front] & 15], pap) : pap)
                           : !(b & (0x80 >> i))
                           ? ((q[i] & (PX_PAINT | PX_KNOWN)) == PX_PAINT   /* [clash.cells]: the tile under a sprite's */
                              ? ((q[i] & PX_BG) ? PAPER(palette[q[i] & 15]) : INKP(palette[q[i] & 15], pap))
                              : q[i] == PX_COVER ? pap : PAPER(pap))
                           : hid && (((q[i] & PX_BLIT) && !game_clash_show) || game_clash_hide) ? INKP(pap, pap)
                           : INKP((q[i] & PX_KNOWN) ? palette[q[i] & 15] : cink, pap);
                continue;
            }
            if ((a & 0x80) && flash) { uint32_t t = ink; ink = paper; paper = t; }
            for (int i = 0; i < 8; i++)   /* inside a sprite ([clash.sprite_cover]) the paper hides the picture */
                *out++ = (b & (0x80 >> i)) ? INKP(ink, paper) : px[y * 256 + x * 8 + i] == PX_COVER ? paper : PAPER(paper);
        }
    }
    place_background();
    if (state_plain) return;
    if (help_on || menu_on) { bg_view.img = NULL; if (help_on) draw_help(); else draw_menu(); }
    else if (lt_frames > LT_SHOW) draw_lt();
    else if (frame_no < toast_until) {   /* a dark band across the top, the line in the middle */
        int len = (int)strlen(toast);
        for (int i = 0; i < SW * 11; i++) pix[i] = 0xFF000000 | (pix[i] >> 2 & 0x3F3F3F);
        text_at((SW - len * FW) / 2, 2, toast, len, palette[15]);
    } else if (type_show && !kb_shown()) draw_type();
    if (!help_on && !menu_on && lt_frames <= LT_SHOW && kb_shown()) draw_kb();
}
/* ---- the bezel (--bezel FILE: the launcher's Bezel option, a Bezel Project frame made a QOI): round the picture at
 * full screen only (a window keeps the picture's own shape); video.c puts the picture in its window ---- */
static const char *bezel_file;
static void load_bezel(void) {
    Background b = { 0 };
    long len;
    uint8_t *d = NULL;
    FILE *f = bezel_file && gl_ok ? fopen(bezel_file, "rb") : NULL;
    if (!f) return;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len > 22 && (d = malloc((size_t)len)) != NULL && fread(d, 1, (size_t)len, f) == (size_t)len && qoi_decode(d, len, &b))
        bezel_loaded = bezel_on = video_bezel(b.img, b.w, b.h);   /* video.c keeps it in a texture, the pixels freed */
    fclose(f);
    free(d);
    free(b.img);
}
static void present(void) {
    if (gl_ok) {
        video_background(&bg_view);
        video_bezel_show(bezel_on && full_screen());
        video_present(pix, frame_no);
    } else {
#ifdef _WIN32
        BITMAPINFO bmi = { { sizeof(BITMAPINFOHEADER), SW, -SH, 1, 32, BI_RGB } };
        RECT rc;
        HWND h = hwnd();
        HDC dc = GetDC(h);
        GetClientRect(h, &rc);
        StretchDIBits(dc, 0, 0, rc.right, rc.bottom, 0, 0, SW, SH, pix, &bmi, DIB_RGB_COLORS, SRCCOPY);
        ReleaseDC(h, dc);
#endif   /* Linux: OpenGL 2 or nothing (open_window says so) */
    }
}
static void set_title(void) {   /* "<game> (ZX Recomp)" (the user, 2026-12-05); the Pause key's pause, shown nowhere else */
    char title[MAX_PATH + 64];
    sprintf(title, "%s (ZX Recomp)%s", game_title, paused && !menu_on && !help_on ? " [PAUSED]" : "");
    SDL_SetWindowTitle(wnd, title);
}
/* until then a pointer motion chooses nothing in the menu: the window changed size under a pointer that did not move
   (full screen on from the menu put the row above under it, and it was chosen) */
static Uint64 hover_quiet;
static void quiet_hover(void) { hover_quiet = SDL_GetPerformanceCounter() + SDL_GetPerformanceFrequency() / 2; }
static void toggle_fullscreen(void) {     /* borderless window over the whole monitor (SDL's desktop full screen) */
    int on = !full_screen();
    SDL_SetWindowFullscreen(wnd, on);
    video_ini_set("fullscreen", on ? "on" : "off");   /* kept for the next start (the launcher takes it too) */
    quiet_hover();
}
static void toggle_clash(void) { clash_on = !clash_on; video_ini_set("clash", clash_on ? "on" : "off"); }   /* F3 */
static void toggle_bg(void) { bg_on = !bg_on; video_ini_set("bg", bg_on ? "on" : "off"); }   /* F4 */
static int help_swap;   /* F1 with no border: shown with the mini one, which its text needs */
static void frame_border(int px) {
    border_px = px;
    if (gl_ok) video_frame(SW, SH);
}
static void toggle_help(void) {
    help_on = !help_on;
    if (help_on && border_px == 0) { frame_border(32); help_swap = 1; }
    else if (!help_on && help_swap) { frame_border(0); help_swap = 0; }
    set_title();
}
static void set_border(int px) {   /* F6: full, mini, none; a window keeps its height */
    int w, h;
    help_swap = 0;
    border_px = px;
    if (!wnd) return;
    frame_border(px);
    video_ini_set("border", border_name());
    if (!(SDL_GetWindowFlags(wnd) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED)) && SDL_GetWindowSize(wnd, &w, &h))
        SDL_SetWindowSize(wnd, h * SW / SH, h);
    set_title();
}
static int border_from(const char *name) {   /* -1: not a border name */
    return !strcmp(name, "full") ? 48 : !strcmp(name, "mini") ? 32 : !strcmp(name, "none") ? 0 : -1;
}
static void next_border(int step) {   /* full, mini, none */
    static const int px[3] = { 48, 32, 0 };
    set_border(px[((border_px == 48 ? 0 : border_px == 32 ? 1 : 2) + step + 3) % 3]);
}
static void toggle_music(void) {   /* beeper -> synth -> AY, each where the game has it (piano, guitar: --music only) */
    if (ay_music) ay_music = 0, instrument = INSTR_BEEPER;
    else if (instrument == INSTR_BEEPER && game_audio) instrument = INSTR_SYNTH;
    else if (game_bank_len) ay_music = 1, instrument = INSTR_BEEPER;
    else instrument = INSTR_BEEPER;
    video_ini_set("music", ay_music ? "ay" : instr_names[instrument]);
    music_apply();
    memset(voices, 0, sizeof voices);
    memset(sfx, 0, sizeof sfx);
    nnotes = 0;   /* the last frame's notes, not yet mixed: else they sound over the beeper on resume */
}
static void menu_open(void) { menu_on = 1; menu_page = 0; menu_sel = M_RESUME; set_title(); }
static void menu_close(void) { menu_on = paused = 0; set_title(); }   /* back to the game, paused or not before */
static void menu_page_to(int page) { menu_page = page; menu_sel = page ? M_BACK : M_CHEATS; }
static void shade_open(int from_key) {   /* the shaders' page, on the one in use */
    if (!menu_on) menu_open();
    shade_orig = video_index();
    shade_key = from_key;
    menu_page = 2;
    menu_sel = shade_orig < MAX_SHADE ? M_SHADE + shade_orig : M_BACK;
}
static void shade_close(int keep) {   /* Enter: the one under the cursor; Esc: back to the one before */
    if (!keep) video_set(shade_orig);
    if (shade_key) menu_close();
    else { menu_page = 0; menu_sel = M_SHADER; set_title(); }
}
/* the shaders' page shows the one the cursor rests on, a quarter of a second after it stops there (heavy presets
   take seconds to compile: not each one it passes) */
static void shade_rest(void) {
    static int seen = -1;
    static Uint64 since;
    Uint64 now = SDL_GetPerformanceCounter();
    if (!menu_on || menu_page != 2 || menu_sel < M_SHADE) { seen = -1; return; }
    if (menu_sel != seen) { seen = menu_sel; since = now; return; }
    if (now - since >= SDL_GetPerformanceFrequency() / 4 && menu_sel - M_SHADE != video_index()) {
        video_set(menu_sel - M_SHADE);
        set_title();
    }
}
static void menu_back(void) {   /* Esc, B: the cheats go back to the menu, the shaders too (the one before back) */
    if (menu_page == 2) shade_close(0); else if (menu_page) menu_page_to(0); else menu_close();
}
static void menu_move(int step) { do menu_sel = (menu_sel + step + M_ITEMS) % M_ITEMS; while (!menu_has(menu_sel)); }
static void menu_act(int dir) {   /* -1 left, 1 right, 0 Enter or A */
    switch (menu_sel) {
    case M_RESUME: if (!dir) menu_close(); break;
    case M_SAVE: case M_LOAD:   /* left and right: the slot (the same for both); Enter: done at once, back to the game */
        if (dir) state_slot = (state_slot - 1 + dir + STATE_SLOTS) % STATE_SLOTS + 1;
        else { state_req = menu_sel == M_SAVE ? 1 : 2; menu_close(); }
        break;
    case M_SHADER: if (!dir) shade_open(0); else { video_select(dir); set_title(); } break;
    case M_CLASH: toggle_clash(); break;
    case M_BG: toggle_bg(); break;
    case M_MUSIC: toggle_music(); break;
    case M_STEREO: stereo = !stereo; video_ini_set("stereo", stereo ? "on" : "off"); break;
    case M_RUMBLE:   /* on: a short one, to feel it */
        rumble_on = !rumble_on;
        video_ini_set("rumble", rumble_on ? "on" : "off");
        if (rumble_on && pad) SDL_RumbleGamepad(pad, 0x6000, 0xC000, 150);
        break;
    case M_BORDER: next_border(dir < 0 ? -1 : 1); break;
    case M_FULL: toggle_fullscreen(); break;
    case M_BEZEL:
        bezel_on = !bezel_on;
        video_ini_set("bezel", bezel_on ? "on" : "off");
        break;
    case M_KEYS: if (!dir) toggle_help(); break;
    case M_KB: if (!dir) { kb_on = pad_used = 1; menu_close(); } break;
    case M_QUIT: if (!dir) exit(0); break;
    case M_CHEATS: if (!dir) menu_page_to(1); break;
    case M_BACK: if (!dir) { if (menu_page == 2) shade_close(1); else menu_page_to(0); } break;
    default:
        if (menu_sel >= M_SHADE) {
            if (!dir) { video_set(menu_sel - M_SHADE); shade_close(1); }
        } else if (menu_sel >= M_CHEAT) {
            cheat_on[menu_sel - M_CHEAT] = !cheat_on[menu_sel - M_CHEAT];
            cheats_apply(menu_sel - M_CHEAT);
        }
    }
}
static void frame_point(float x, float y, int *fx, int *fy) {   /* a window point in frame pixels */
    int w = 1, h = 1, vw, vh;
    float px, py, pw, ph;
    SDL_GetWindowSize(wnd, &w, &h);   /* the mouse's units */
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (gl_ok && video_picture(&px, &py, &pw, &ph)) {   /* where video.c drew it (in a bezel's window: not centred) */
        *fx = (int)((x - px * w) * SW / (pw * w));
        *fy = (int)((y - py * h) * SH / (ph * h));
        return;
    }
    vw = w; vh = gl_ok ? w * SH / SW : h;   /* video.c: the largest picture with the frame's proportions, centred; GDI fills the window */
    if (vh > h) { vh = h; vw = h * SW / SH; }
    *fx = ((int)x - (w - vw) / 2) * SW / vw;
    *fy = ((int)y - (h - vh) / 2) * SH / vh;
}
static void first_pad(void) {   /* the first controller connected, if any */
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    if (ids && n) pad = SDL_OpenGamepad(ids[0]);
    SDL_free(ids);
}
static void on_event(const SDL_Event *e) {
    SDL_Keycode k = e->key.key;
    int first = e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat;   /* not the key's auto-repeat */
    switch (e->type) {
    case SDL_EVENT_QUIT: exit(0);
    case SDL_EVENT_GAMEPAD_ADDED: if (!pad) pad = SDL_OpenGamepad(e->gdevice.which); return;
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (pad && SDL_GetGamepadID(pad) == e->gdevice.which) { SDL_CloseGamepad(pad); pad = NULL; kb_on = type_show = 0; first_pad(); }
        return;
    /* mouse: right click opens and closes the menu; in it, pointing chooses, a click acts (on "<": back
       one), the wheel moves; any click leaves the keys page */
    case SDL_EVENT_MOUSE_WHEEL: if (menu_on && !help_on) menu_move(e->wheel.y > 0 ? -1 : 1); return;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e->button.button == SDL_BUTTON_RIGHT) { if (help_on) toggle_help(); else if (menu_on) menu_close(); else menu_open(); return; }
        if (e->button.button != SDL_BUTTON_LEFT) return;
        if (help_on) { toggle_help(); return; }
        /* fall through: a click in the menu */
    case SDL_EVENT_MOUSE_MOTION:
        if (e->type == SDL_EVENT_MOUSE_MOTION && SDL_GetPerformanceCounter() < hover_quiet) return;
        if (menu_on && !help_on) {
            int fx, fy, i, click = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            frame_point(click ? e->button.x : e->motion.x, click ? e->button.y : e->motion.y, &fx, &fy);
            if ((i = menu_hit(fx, fy)) >= 0) {
                menu_sel = i;
                if (click) menu_act(fx >= menu_vx[i] && fx < menu_vx[i] + 2 * FW ? -1 : 0);
            }
        }
        return;
    case SDL_EVENT_KEY_DOWN:
        if (!menu_on) pad_used = kb_on = type_show = 0;   /* no keyboard on the screen for who has one */
        break;
    case SDL_EVENT_WINDOW_RESIZED: case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: quiet_hover(); return;
    default: return;
    }
    if (k == SDLK_RETURN && (e->key.mod & SDL_KMOD_ALT)) { if (first) toggle_fullscreen(); return; }   /* Alt+Enter */
    if (e->key.mod & SDL_KMOD_ALT) return;   /* no other Alt keys (Alt+F4 closes: SDL's) */
    if (first && k == SDLK_ESCAPE) {   /* the keys page goes back where it came from, the cheats to the menu */
        if (help_on) toggle_help(); else if (menu_on) menu_back(); else menu_open();
        return;
    }
    if (menu_on && !help_on) {
        if (k == SDLK_UP || k == SDLK_DOWN) { menu_move(k == SDLK_UP ? -1 : 1); return; }
        if (k == SDLK_LEFT || k == SDLK_RIGHT) { menu_act(k == SDLK_LEFT ? -1 : 1); return; }
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) { if (first) menu_act(0); return; }
    }
    if (first && k == SDLK_F11) { toggle_fullscreen(); return; }
    if (first && k == SDLK_F1) { toggle_help(); return; }
    if (first && k == SDLK_F3 && game_clash) { toggle_clash(); return; }
    if (first && k == SDLK_F4 && game_backgrounds) { toggle_bg(); return; }
    if (first && k == SDLK_F7 && (game_audio || game_bank_len)) { toggle_music(); return; }
    if (first && k == SDLK_F6) { next_border(1); return; }
    if (first && (k == SDLK_F8 || k == SDLK_F9)) { state_req = k == SDLK_F8 ? 1 : 2; return; }   /* save, load: the menu's slot */
    if (first && k == SDLK_PAUSE) { paused = !paused; set_title(); return; }
    if (first && k == SDLK_F2 && gl_ok && (e->key.mod & SDL_KMOD_SHIFT)) { shade_open(1); return; }
    if ((k == SDLK_F2 || k == SDLK_F5) && gl_ok) { video_select(k == SDLK_F5 ? 0 : 1); set_title(); }
}
/* the picture while the window is being moved or sized (SDL's events wait for that till it ends) */
static bool SDLCALL on_watch(void *data, SDL_Event *e) {
    (void)data;
    if (e->type == SDL_EVENT_WINDOW_EXPOSED) present();
    return true;
}
static void open_window(void) {
    float scale;
    if (!sdl_load()) die("SDL3.dll is missing or too old: it goes next to the game's exe, or in the folder above it.");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) die(SDL_GetError());
#ifdef _WIN32
    atexit(SDL_Quit);
#endif   /* Linux: none; SDL_Quit (or closing the OpenGL context) at exit crashed in Mesa's own exit handler, Wayland and
            X11 alike: the system frees it all */
    /* at the screen's real resolution (SDL's windows are in pixels, per monitor): a window Windows stretches
       blurs the shaders' masks */
    scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (scale <= 0) scale = 1;
    wnd = SDL_CreateWindow(game_title, (int)(SW * SCALE * scale), (int)(SH * SCALE * scale),
                           SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!wnd) wnd = SDL_CreateWindow(game_title, (int)(SW * SCALE * scale), (int)(SH * SCALE * scale), SDL_WINDOW_RESIZABLE);
    if (!wnd) die(SDL_GetError());
#ifndef _WIN32   /* the game's icon (Windows: game.ico in the exe; a Linux executable holds none): its sprite, from game.c */
    if (game_icon_size) {
        SDL_Surface *icon = SDL_CreateSurfaceFrom(game_icon_size, game_icon_size, SDL_PIXELFORMAT_RGBA32,
                                                  (void *)game_icon, game_icon_size * 4);
        if (icon) { SDL_SetWindowIcon(wnd, icon); SDL_DestroySurface(icon); }
    }
#endif
    gl_ok = video_open(wnd, SW, SH);
#ifndef _WIN32
    if (!gl_ok) die("OpenGL 2 is needed (no picture without it).");   /* Windows draws with GDI then */
#endif
    load_bezel();
    SDL_AddEventWatch(on_watch, NULL);
    set_title();
}
static void pump(void) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) on_event(&e);
}

/* ---- input ---- */
static int held(SDL_Keycode k) { return SDL_GetKeyboardState(NULL)[SDL_GetScancodeFromKey(k, NULL)]; }
/* The controller in XInput's layout (A the bottom button, B the right one: by place, as SDL gives any
 * controller's), for the code below written for it; 0: none, or the window not in front. */
static int pad_get(XINPUT_GAMEPAD *g) {
    static const struct { int b; WORD x; } map[] = {
        { SDL_GAMEPAD_BUTTON_SOUTH, XINPUT_GAMEPAD_A }, { SDL_GAMEPAD_BUTTON_EAST, XINPUT_GAMEPAD_B },
        { SDL_GAMEPAD_BUTTON_WEST, XINPUT_GAMEPAD_X }, { SDL_GAMEPAD_BUTTON_NORTH, XINPUT_GAMEPAD_Y },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER },
        { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER },
        { SDL_GAMEPAD_BUTTON_START, XINPUT_GAMEPAD_START }, { SDL_GAMEPAD_BUTTON_BACK, XINPUT_GAMEPAD_BACK },
        { SDL_GAMEPAD_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB }, { SDL_GAMEPAD_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB },
        { SDL_GAMEPAD_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP }, { SDL_GAMEPAD_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN },
        { SDL_GAMEPAD_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT }, { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT },
    };
    memset(g, 0, sizeof *g);
    if (pad_in) return fread(g, sizeof *g, 1, pad_in) == 1;
    if (!pad || SDL_GetKeyboardFocus() != wnd) return 0;
    for (int i = 0; i < (int)(sizeof map / sizeof *map); i++)
        if (SDL_GetGamepadButton(pad, (SDL_GamepadButton)map[i].b)) g->wButtons |= map[i].x;
    g->sThumbLX = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    g->sThumbLY = (SHORT)~SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);   /* SDL's y goes down, XInput's up */
    g->sThumbRX = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
    g->sThumbRY = (SHORT)~SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
    g->bLeftTrigger = (BYTE)(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) >> 7);   /* 0-32767 -> 0-255 */
    g->bRightTrigger = (BYTE)(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) >> 7);
    return 1;
}
static void press(int code) { keyrow[code >> 3] &= (uint8_t)~(1 << (code & 7)); }
static void press_two(const signed char *k) { for (int i = 0; i < 2; i++) if (k[i] >= 0) press(k[i]); }   /* -2: none */
int key_down(int code) { return !(keyrow[code >> 3] & 1 << (code & 7)); }

/* Pad controls the game never sees: BACK + START together = the menu (and back), right stick
 * left/right = previous/next shader, right stick click = colour clash fix (F3; the left stick's
 * click went off by itself while moving; full screen is in the menu). In the menu: d-pad or left
 * stick to move and change, A to choose, B to go back. Act once per press. */
enum { P_NEXT = 1, P_PREV = 2, P_MENU = 8, P_CLASH = 16, P_UP = 32, P_DOWN = 64, P_LEFT = 128,
       P_RIGHT = 256, P_A = 512, P_B = 1024 };
static int pad_lt_held(const XINPUT_GAMEPAD *g) { return game_pad_lt_help[0] && g->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD; }
static void pad_system(const XINPUT_GAMEPAD *g) {
    static int prev;
    const WORD menu = XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START, b = g->wButtons;
#define STICK(v, bit, sign) ((sign) * (v) > ((prev & (bit)) ? 12000 : 24000))   /* lower release point: no jitter */
    int now = 0, hit;
    if (STICK(g->sThumbRX, P_NEXT, 1)) now |= P_NEXT;
    if (STICK(g->sThumbRX, P_PREV, -1)) now |= P_PREV;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) || STICK(g->sThumbLY, P_UP, 1)) now |= P_UP;
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) || STICK(g->sThumbLY, P_DOWN, -1)) now |= P_DOWN;
    if ((b & XINPUT_GAMEPAD_DPAD_LEFT) || STICK(g->sThumbLX, P_LEFT, -1)) now |= P_LEFT;
    if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) || STICK(g->sThumbLX, P_RIGHT, 1)) now |= P_RIGHT;
#undef STICK
    if (b & XINPUT_GAMEPAD_RIGHT_THUMB) now |= P_CLASH;
    if ((b & menu) == menu) now |= P_MENU;
    if (b & XINPUT_GAMEPAD_A) now |= P_A;
    if (b & XINPUT_GAMEPAD_B) now |= P_B;
    hit = now & ~prev;
    prev = now;
    if (help_on) { if (hit & (P_A | P_B | P_MENU)) toggle_help(); return; }
    if (menu_on) {
        if (hit & (P_UP | P_DOWN)) menu_move(hit & P_UP ? -1 : 1);
        if (hit & (P_LEFT | P_RIGHT)) menu_act(hit & P_LEFT ? -1 : 1);
        if (hit & P_A) menu_act(0);
        else if (hit & P_B) menu_back();
        else if (hit & P_MENU) menu_close();
        return;
    }
    if (hit & P_MENU) { menu_open(); return; }
    if (pad_lt_held(g)) return;   /* [pad.lt] has the right stick and its click */
    if ((hit & (P_NEXT | P_PREV)) && gl_ok) { video_select(hit & P_NEXT ? 1 : -1); set_title(); }
    if ((hit & P_CLASH) && game_clash) toggle_clash();
}

/* [pad] fourway: the Horace games check up and down before left and right, so a stick pushed
 * sideways a little off the horizontal went up or down. A diagonal keeps one axis: the stick's
 * longer one; on the D-pad or the arrows, the direction just added (rolling the thumb to turn
 * early in a maze), and while both stay held, the same one. */
#define STICK_DEAD 20000   /* 61% of the left stick's travel (XInput's 7849 moved at a touch, and half of it still did) */
static uint8_t one_axis(uint8_t joy, int dx, int dy) {
    static uint8_t last, sideways;
    const uint8_t h = J_LEFT | J_RIGHT, v = J_UP | J_DOWN;
    int diagonal = (joy & h) && (joy & v);
    if (diagonal && (double)dx * dx + (double)dy * dy >= (double)STICK_DEAD * STICK_DEAD) sideways = abs(dx) >= abs(dy);
    else if (diagonal && !((last & h) && (last & v))) sideways = !(last & h);
    last = joy;
    return diagonal ? (uint8_t)(joy & ~(sideways ? v : h)) : joy;
}
/* The left stick by its angle, beyond the dead zone: eight sectors of 45 degrees, so a diagonal
 * takes a push near 45 degrees (two separate axis thresholds made one from about 15 degrees off
 * an axis: Head over Heels walked diagonally when meant straight). */
static uint8_t stick_dirs(int x, int y) {
    static const uint8_t dirs[8] = { J_RIGHT, J_RIGHT | J_UP, J_UP, J_UP | J_LEFT, J_LEFT, J_LEFT | J_DOWN,
                                     J_DOWN, J_DOWN | J_RIGHT };
    const double dead = STICK_DEAD;
    if ((double)x * x + (double)y * y < dead * dead) return 0;
    return dirs[(int)floor(atan2(y, x) / (PI / 4) + 0.5) & 7];
}
/* [pad.lt]: with the left trigger held the buttons press other keys (Elite has more commands than a controller has
 * buttons). One pressed with it held stays so till let go, whatever the trigger does: no shot when the trigger goes first.
 * START reaches the game when let go: read_keys' own. Takes out of g what it used */
static void pad_lt(XINPUT_GAMEPAD *g) {
    static const WORD dpad[4] = { XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT };
    static unsigned was, taken;
    unsigned now = 0;
    const int rs[4] = { g->sThumbRY, -g->sThumbRY, -g->sThumbRX, g->sThumbRX };
    for (int i = 0; i < 6; i++) if (g->wButtons & pad_buttons[i]) now |= 1u << i;
    for (int i = 0; i < 4; i++) if (g->wButtons & dpad[i]) now |= 1u << (7 + i);
    if (g->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) now |= 1u << 11;
    if (g->wButtons & XINPUT_GAMEPAD_LEFT_THUMB) now |= 1u << 12;
    if (g->wButtons & XINPUT_GAMEPAD_RIGHT_THUMB) now |= 1u << 13;
    for (int i = 0; i < 4; i++) if (rs[i] > (was & 1u << (14 + i) ? 12000 : 24000)) now |= 1u << (14 + i);   /* as pad_system's */
    if (pad_lt_held(g)) { taken |= now & ~was; lt_frames++; } else lt_frames = 0;
    taken &= now;
    was = now;
    for (int i = 0; i < 18; i++)
        if (taken & 1u << i) {
            press_two(game_pad_lt[i]);
            if (i < 6) g->wButtons &= (WORD)~pad_buttons[i];
            else if (i >= 7 && i < 11) g->wButtons &= (WORD)~dpad[i - 7];
            else if (i == 11) g->bRightTrigger = 0;
            else if (i >= 14) g->sThumbRY = 0;
        }
}
int kb_typing(void) { return kb_on || type_show; }   /* [pad] flag_at */
int kb_delete(void) {   /* [[pad.type]] delete: CAPS SHIFT + 0 pressed anew, for a game that has no delete of its own */
    static int was;
    const int now = !(keyrow[0] & 1) && !(keyrow[4] & 1), hit = now && !was;
    was = now;
    return hit;
}
/* The keyboard on the screen: the Spectrum's keys, for who has only the controller; BACK opens and closes it in every game
 * (let go alone: with START it is the menu) and does nothing else (the user, 2026-12-16). [[pad.type]]: the game waits for
 * a number or a name: a few keys in a row, or the whole keyboard, come up by themselves; BACK gives up, where the game has
 * a key for it. The stick or the D-pad chooses (kept held: on and on), A presses, X is ENTER, B deletes (CAPS SHIFT + 0), Y
 * is SPACE. CAPS and SYM stay for the next key. A key is down as long as
 * its button, 6 frames at least (24 in a row: Saboteur's blinking cursor reads the keys now and then), and no more once the game has taken it ([[pad.type]]: not waiting); pressed while the game
 * is not waiting yet, or faster than it takes them, they come in turn. Takes the stick and the buttons out of g meanwhile: the game goes on running */
static int kb_key(int b, int full, signed char down[2]) {   /* the keys a button (A B X Y: 16 32 64 128; 256: leave) types; 0: none */
    const PadType *t = &game_pad_type[type_set - 1];   /* not while !full: then there is one */
    const int own = type_show != 0;
    down[0] = down[1] = -2;
    if (b & 16 && full) {
        const char k = kb_keys[kb_row][kb_col];
        if (k == 2 || k == 3) kb_shift ^= k - 1;
        else {
            down[0] = (signed char)kb_code(kb_row, kb_col);
            if (kb_shift) down[1] = kb_shift & 1 ? 0 : 7 * 8 + 1;   /* both: extended mode, no game's */
            kb_shift = 0;
        }
    } else if (b & 16) {
        for (int r = 0; r < 4; r++) for (int c = 0; c < 10; c++)
            if (kb_keys[r][c] == t->keys[type_at]) down[0] = (signed char)kb_code(r, c);
    } else if (b & 64) down[0] = 6 * 8;                         /* ENTER */
    else if (b & 32) {   /* CAPS SHIFT + 0, unless the game has no use for it */
        if (!own || !strchr(t->keys, '~')) { down[0] = 0; down[1] = 4 * 8; }
    }
    else if (b & 128) down[0] = 7 * 8;                          /* SPACE */
    else down[0] = t->leave;
    return down[0] >= 0;
}
static void pad_type(XINPUT_GAMEPAD *g) {
    static int was, held_for, button, down_for, closed, left;
    static signed char down[2] = { -2, -2 };
    static struct { signed char key[2]; int button; } next[17];   /* typed faster than the game takes them: none is lost */
    static int ahead, gap, kept;   /* how many; frames with no key between two; the button is still down for this one */
    static int asked, asked_for;
    const int dirs = stick_dirs(g->sThumbLX, g->sThumbLY), busy = !pad_asked && asked_for;   /* its "at" not reached in this frame: it deals with a key */
    int now, hit, step, full, set;
    if (pad_asked) { asked = pad_asked; asked_for = 12; }   /* "at": a waiting loop may go round slower than the frames */
    else if (asked_for) { asked_for--; pad_asked = asked; }
    set = game_pad_typing();
    pad_asked = 0;
    if (kb_back) {
        kb_back = 0;
        if (type_show && !kb_shown() && game_pad_type[type_set - 1].leave >= 0) { ahead = kb_key(256, 0, next[0].key); next[0].button = 256; }
        else if (kb_shown()) { if (!kb_on) closed = 28; kb_on = type_show = 0; }
        else kb_on = 1;
    }
    if (set) kb_top = strchr(game_pad_type[set - 1].keys, '^') != NULL;
    else if (!kb_on && !type_show) kb_top = 0;
    if (test_frames && set && !type_show) fprintf(stderr, "typing %u %d\n", frame_no, set);   /* pad_play.py looks for it */
    if (set && !game_pad_type[set - 1].keys[0] && !kb_on) {   /* no keys to show: the stick and A press these ("press any key") */
        const signed char *k = game_pad_type[set - 1].stick;
        int fire = g->wButtons & XINPUT_GAMEPAD_A || g->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
        if (dirs & J_LEFT || g->wButtons & XINPUT_GAMEPAD_DPAD_LEFT) press(k[0]);
        if (dirs & J_RIGHT || g->wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) press(k[1]);
        if (fire) press(k[2]);
        return;
    }
    now = (dirs & J_LEFT || g->wButtons & XINPUT_GAMEPAD_DPAD_LEFT ? 1 : 0) | (dirs & J_RIGHT || g->wButtons & XINPUT_GAMEPAD_DPAD_RIGHT ? 2 : 0)
        | (dirs & J_UP || g->wButtons & XINPUT_GAMEPAD_DPAD_UP ? 4 : 0) | (dirs & J_DOWN || g->wButtons & XINPUT_GAMEPAD_DPAD_DOWN ? 8 : 0);
    for (int i = 0; i < 4; i++) if (g->wButtons & pad_buttons[i]) now |= 16 << i;   /* A B X Y */
    hit = now & ~was;
    was = now;
    if (down_for) {
        if (hit & button || !(now & button)) kept = 0;
        if ((kb_on || set) && (down_for < (kb_shown() ? 6 : 24) || kept)) { down_for++; press_two(down); }
        else { down_for = 0; gap = 5; }   /* the ROM takes the same key again after 5 frames without it */
    } else if (gap) gap--;
    if (set && pad_used && !closed) {
        if (set != type_set) type_at = ahead = 0;
        if (!type_show && !kb_on) hit = ahead = 0;   /* what was held when it came up is not for it */
        type_set = set;
        type_show = 28;   /* not waiting for a moment: Elite lets 20 frames go by between two keys */
    } else if (type_show) type_show--;
    if (closed) closed = set ? 28 : closed - 1;   /* closed by the player: not again until the game has stopped waiting a while */
    if (!pad_used) type_show = kb_on = 0;
    if (!type_show && !kb_on) {   /* the buttons still down when it went are not the game's till let go */
        ahead = 0;
        left &= now;
        for (int i = 0; i < 4; i++) if (left & 16 << i) g->wButtons &= (WORD)~pad_buttons[i];
        return;
    }
    left = now;
    full = kb_shown();
    held_for = now & 15 ? held_for + 1 : 0;
    step = held_for == 1 || (held_for > 15 && held_for % 4 == 0) || hit & 15;
    if (step && full) {
        kb_col = (kb_col + (now & 2 ? 1 : now & 1 ? 9 : 0)) % 10;
        kb_row = (kb_row + (now & 8 ? 1 : now & 4 ? 3 : 0)) % 4;
    } else if (step && set) {
        int n = (int)strcspn(game_pad_type[set - 1].keys, "~^");
        type_at = (type_at + (now & 2 ? 1 : now & 1 ? n - 1 : 0)) % n;
    }
    if (hit & 0xF0 && ahead < 16 && kb_key(hit & 0xF0, full, next[ahead].key)) next[ahead++].button = hit & 0xF0;
    if (ahead && !down_for && !gap && (kb_on || set) && !busy) {
        memcpy(down, next[0].key, sizeof down);
        button = next[0].button;
        memmove(next, next + 1, --ahead * sizeof *next);
        kept = !ahead;
        down_for = 1;
        press_two(down);
    }
    g->wButtons &= XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER;
    g->sThumbLX = g->sThumbLY = 0;
}
static void read_keys(void) {
    XINPUT_GAMEPAD gp;
    uint8_t joy = 0, button_joy = 0;   /* button_joy: buttons [pad] gives a joystick direction (Pentagram's X: down, jump) */
    int dx = 0, dy = 0;   /* left stick */
    memset(keyrow, 0x1F, 8);
    kempston = 0;
    if (test_in) {   /* --input in the window too (shaders, backgrounds): then the keyboard */
        if (fread(keyrow, 1, 8, test_in) == 8) return;
        fclose(test_in);
        test_in = NULL;
        memset(keyrow, 0x1F, 8);
    }
    if (!pad_in) {
        if (SDL_GetKeyboardFocus() != wnd) return;
        for (int r = 0; r < 8; r++)
            for (int b = 0; b < 5; b++)
                for (int k = 0; k < 2; k++)
                    if (keymap[r][b][k] && held(keymap[r][b][k])) press(r * 8 + b);
        joy |= (held(SDLK_LEFT) ? J_LEFT : 0) | (held(SDLK_RIGHT) ? J_RIGHT : 0) | (held(SDLK_DOWN) ? J_DOWN : 0)
             | (held(SDLK_UP) ? J_UP : 0) | (held(SDLK_RCTRL) ? J_FIRE : 0);
    }
    if (pad_get(&gp)) {
        const XINPUT_GAMEPAD *g = &gp;
        /* START and BACK act when let go, START until the game has looked at its key, 12 frames at least (Elite's title
           takes a key every 11 frames) and 60 at most (Mikie's menu looks every 35 or so), and only if the other one was not pressed meanwhile nor
           the menu opened: BACK + START open the menu, and the games whose pause is on START took it from the first of
           the two and came back from the menu paused */
        static int down[2], spoilt[2], pulse, seen, lt;   /* START, BACK; START: frames down, looked at, pressed with the left trigger held ([pad.lt]) */
        pad_system(g);
        for (int k = 0; k < 2; k++) {
            WORD me = pad_buttons[6 + k], other = pad_buttons[7 - k];
            if (g->wButtons & me) {
                if (!down[k]) { down[k] = 1; spoilt[k] = 0; if (!k) lt = pad_lt_held(g); }
                if ((g->wButtons & other) || menu_on || help_on) spoilt[k] = 1;
            } else if (down[k]) {
                down[k] = 0;
                if (!spoilt[k]) { if (k) kb_back = 1; else { pulse = 1; seen = 0; } }
            }
        }
        if (menu_on || help_on) { memset(keyrow, 0x1F, 8); return; }   /* opened just now: nothing for the game */
        if (g->wButtons || g->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD || stick_dirs(g->sThumbLX, g->sThumbLY)) pad_used = 1;
        if (game_pad_lt_help[0]) pad_lt(&gp);
        pad_type(&gp);
        dx = g->sThumbLX;
        dy = g->sThumbLY;
        joy |= stick_dirs(dx, dy);
        if (g->wButtons & XINPUT_GAMEPAD_DPAD_LEFT) joy |= J_LEFT;
        if (g->wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) joy |= J_RIGHT;
        if (g->wButtons & XINPUT_GAMEPAD_DPAD_DOWN) joy |= J_DOWN;
        if (g->wButtons & XINPUT_GAMEPAD_DPAD_UP) joy |= J_UP;
        if (g->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) joy |= J_FIRE;
        for (int i = 0; i < 10; i++)
            if (i < 6 ? (g->wButtons & pad_buttons[i]) != 0 : i == 6 ? pulse > 0 : i == 7 ? g->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD
                : (i == 8 ? g->sThumbRY : -g->sThumbRY) > 24000) {
                const signed char *k = i == 6 && lt ? game_pad_lt[6] : game_pad_keys[i];
                if (i == 6) {
                    for (int j = 0; j < 2; j++) if (pulse > 1 && k[j] >= 0 && rows_read & 1 << (k[j] >> 3)) seen = 1;
                    if (pulse > (seen ? 12 : 60)) { pulse = 0; continue; }
                    pulse++;
                }
                if (k[0] == -1) joy |= J_FIRE;
                else if (k[0] <= -3) button_joy |= 1 << (-3 - k[0]);   /* left right down up */
                else press_two(k);
            }
    }
    rows_read = 0;
    if (game_pad_fourway) joy = one_axis(joy, dx, dy);
    joy |= button_joy;   /* after fourway: the stick's up and X's down together, as forward and jump on the keys */
    if (game_joystick == 0)
        kempston = (uint8_t)(((joy & J_LEFT) << 1) | ((joy & J_RIGHT) >> 1) | (joy & (J_DOWN | J_UP | J_FIRE)));
    else
        for (int i = 0; i < 5; i++)
            if (joy & (1 << i)) {
                int k = game_joystick == 4 ? game_joy_key(i) : joy_keys[game_joystick][i];   /* 4: keys from [pad] */
                if (k >= 100) kempston |= (uint8_t)(1 << (k - 100));   /* [pad.now]: the player put the game on a Kempston */
                else if (k >= 0) press(k);
            }
}
/* [taps] (Travel with Trashman's name and flights): the game looks at the keys once every 10 frames, so a press shorter
   than that was often lost (half of those of a tenth of a second, on the Spectrum too). One made while it waits stays
   down until it has looked, once, and ends the wait; a key already down, or pressed anywhere else in the game, is as it always was */
static int taps_left;   /* frames of the wait left, at most: never down for good */
static uint8_t tap[9];  /* the keyrows and the Kempston joystick */
static int taps_once;   /* a key held since before does not repeat: one press, one step (Monty on the Run's menu) */
void taps_wait(int once) { taps_left = once ? 250 : 30; taps_once = once; }
void taps_read(void) { taps_left = 0; memset(tap, 0, sizeof tap); }
int taps_now(void) { int n = 0; for (int r = 0; r < 9; r++) n |= tap[r]; return n; }
static void keep_taps(void) {
    static uint8_t was[9];
    if (taps_left && !--taps_left) taps_read();
    for (int r = 0; r < 9; r++) {
        uint8_t now = r < 8 ? (uint8_t)(~keyrow[r] & 0x1F) : kempston;
        if (taps_left) tap[r] |= (uint8_t)(now & ~was[r]);
        if (taps_left && taps_once) {
            uint8_t old = (uint8_t)(now & was[r] & ~tap[r]);
            if (r < 8) keyrow[r] |= old;
            else kempston &= (uint8_t)~old;
        }
        was[r] = now;
        if (r < 8) keyrow[r] &= (uint8_t)~tap[r];
        else kempston |= tap[r];
    }
}
static int pad_down(WORD buttons) {
    XINPUT_GAMEPAD g;
    return pad_get(&g) && (g.wButtons & buttons);
}
/* Pause, the menu and the keys page hold the game; the menu, shaders and full screen still work */
static void hold(void) {
    const WORD closers = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START;
    XINPUT_GAMEPAD g;
    if (!paused && !help_on && !menu_on) return;
    while (paused || help_on || menu_on) {
        SDL_Delay(20);
        if (pad_get(&g)) pad_system(&g);
        shade_rest();
        render(); present(); pump();
    }
    while (held(SDLK_RETURN) || held(SDLK_SPACE) || held(SDLK_ESCAPE) || pad_down(closers)) {   /* what closed it is not for the game */
        SDL_Delay(20); render(); present(); pump();
    }
}

/* ---- sound: the frame that ended at the last interrupt becomes SAMPLES samples ---- */
static void open_audio(void) {
    SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, RATE };   /* two channels: the same twice unless Stereo */
    SDL_AudioSpec dev;
    int frames = 0, chunk;
    if ((aout = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL)) == NULL) return;
    /* a device that takes a big chunk at once (some Linux sound servers, Bluetooth) would empty a shorter queue at
       each take: keep its chunk and two frames more queued */
    if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(aout), &dev, &frames) && dev.freq > 0) {
        chunk = (int)((int64_t)frames * RATE / dev.freq) + 2 * SAMPLES;
        if (chunk > aout_max) aout_max = chunk;
    }
    SDL_ResumeAudioStreamDevice(aout);
}
typedef struct { double hp_x, hp_y, cab1, cab2; } Amp;
static double amp(Amp *a, double music) {   /* the guitar's: a high-gain amp on all strings together, then the cabinet */
    double h = 0.97 * (a->hp_y + music - a->hp_x), d;   /* high-pass about 200 Hz: tight bass */
    a->hp_x = music;
    a->hp_y = h;
    d = tanh(18.0 * h);                                 /* first stage: hard into saturation */
    d = tanh(3.0 * d + 0.3) - tanh(0.3);                /* second, asymmetric: even harmonics */
    a->cab1 += 0.38 * (d - a->cab1);                    /* cabinet: two poles about 3.3 kHz */
    a->cab2 += 0.38 * (a->cab1 - a->cab2);
    return a->cab2 * 0.85;
}
static void audio_mix(int16_t *out) {   /* the frame that ended at the last interrupt: beeper + instrument, left and right */
    int64_t w0 = (int64_t)next_int - 2 * FRAME_T;
    static double dc_x[2], dc_y[2];
    static Amp amps[2];
    static double bpan, bpan_s;   /* the beeper's place ([audio] pan), and eased */
    int e = 0, n = 0, ae = 0, lev = aud_level;
    for (int i = 0; i < SAMPLES; i++) {
        int64_t s0 = w0 + (int64_t)i * FRAME_T / SAMPLES, s1 = w0 + (int64_t)(i + 1) * FRAME_T / SAMPLES;
        int64_t t = s0, on = 0;
        double m[2] = { 0, 0 }, x;   /* the music, left and right (Stereo off: all in m[0]) */
        while (e < nev && ev_t[e] < s1) {
            int64_t et = ev_t[e] > s0 ? ev_t[e] : s0;
            if (lev) on += et - t;
            t = et;
            bpan = ev_p[e];
            lev = ev_v[e++];
        }
        if (lev) on += s1 - t;
        if (on) bpan_s += (bpan - bpan_s) * PAN_GLIDE;   /* the speaker up: eased, no click */
        else bpan_s = bpan;   /* down all the sample: silent, so at once (Jet Set Willy's jump, 1-8 ms between the beeper
                                 music's notes in the middle, never got to its place eased; the user: "non funziona") */
        for (; n < nnotes && notes[n].t < s1; n++) {
            if (notes[n].sfx) sfx_event(&notes[n]);
            else voice_event(&notes[n]);
        }
        for (int v = 0; v < NVOICE; v++)
            if (voices[v].on) {
                double y = voice_sample(&voices[v], s0);
                if (stereo) pan_add(m, y, game_voice_pan[v] * STEREO_WIDTH); else m[0] += y;
            }
        if (instrument == INSTR_GUITAR) {
            m[0] = amp(&amps[0], m[0]);
            if (stereo) m[1] = amp(&amps[1], m[1]); else amps[1] = amps[0];
        }
        for (int k = 0; k < NSFX; k++)
            if (sfx[k].kind) {
                double y = sfx_sample(&sfx[k], s0);
                if (stereo) pan_add(m, y, sfx[k].place); else m[0] += y;
            }
        if (game_ay) {   /* the AY: its writes up to this sample, then its three channels */
            double ch[3];
            for (; ae < naye && aye_t[ae] < s1; ae++) ay_set(aye_r[ae], aye_v[ae]);
            ay_sample(ch);
            for (int c = 0; c < 3; c++)
                if (stereo) pan_add(m, ch[c] * AY_GAIN * game_ay_gain, (c - 1) * STEREO_WIDTH); else m[0] += ch[c] * AY_GAIN * game_ay_gain;
        }
        for (int c = 0; c < 2; c++) {
            if (c && !stereo) {   /* the same on the right, and its filter's state, so that Stereo on starts smooth */
                out[2 * i + 1] = out[2 * i];
                dc_x[1] = dc_x[0];
                dc_y[1] = dc_y[0];
                break;
            }
            x = (double)on * VOLUME / (s1 - s0);
            x = (stereo ? x * side(bpan_s * BEEPER_WIDTH, c) : x) + m[c] * MUSIC_VOLUME;
            dc_y[c] = x - dc_x[c] + 0.998 * dc_y[c];   /* the speaker's capacitor, as the real Spectrum's (about 14 Hz): a */
            dc_x[c] = x;                               /* beeper left high fades to 0, so no click where the sound device */
            x = dc_y[c];                               /* runs dry */
            out[2 * i + c] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
        }
    }
    aud_level = (uint8_t)lev;
    nev -= e;
    memmove(ev_t, ev_t + e, nev * sizeof *ev_t);
    memmove(ev_v, ev_v + e, nev);
    memmove(ev_p, ev_p + e, nev * sizeof *ev_p);
    nnotes -= n;
    memmove(notes, notes + n, nnotes * sizeof *notes);
    naye -= ae;
    memmove(aye_t, aye_t + ae, naye * sizeof *aye_t);
    memmove(aye_r, aye_r + ae, naye);
    memmove(aye_v, aye_v + ae, naye);
}
static void audio_frame(void) {   /* the frame's sound queued; audio_wait keeps the pace */
    int16_t buf[2 * SAMPLES];   /* left, right */
    if (!aout) {
        nev = 0;
        naye = 0;
        nnotes = 0;
        return;
    }
    audio_mix(buf);
    SDL_PutAudioStreamData(aout, buf, sizeof buf);
}
/* until it is time for the next frame: after this one is shown and before the keys are read, so that what is pressed
 * goes into a frame shown at once (waited for between the two, every press was seen up to 20 ms later) */
static void audio_wait(void) {
    static Uint64 freq, last;
    if (!aout) {   /* no sound device: pace with the clock */
        Uint64 now;
        if (!freq) { freq = SDL_GetPerformanceFrequency(); last = SDL_GetPerformanceCounter(); }
        while ((now = SDL_GetPerformanceCounter()) - last < freq / 50) SDL_Delay(1);
        last += freq / 50;
        if (now - last > freq / 5) last = now;
        return;
    }
    /* aout_max: sample pairs. About 100 ms at most: a device that stops taking sound must not stop the game for good */
    for (int ms = 0; SDL_GetAudioStreamQueued(aout) > aout_max * 2 * (int)sizeof(int16_t) && ms < 100; ms++) SDL_Delay(1);
}

/* ---- frames ---- */
static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFF;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & (0u - (c & 1))); }
    return ~c;
}
static void save_bmp(const char *suffix) {
    char name[MAX_PATH];
    BITMAPFILEHEADER fh = { 0x4D42, 0, 0, 0, sizeof fh + sizeof(BITMAPINFOHEADER) };
    BITMAPINFOHEADER ih = { sizeof ih, SW, -SH, 1, 32, BI_RGB };
    FILE *f;
    sprintf(name, "%s-%s.bmp", shot_prefix, suffix);
    if (!(f = fopen(name, "wb"))) return;
    fh.bfSize = fh.bfOffBits + SW * SH * 4;
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&ih, sizeof ih, 1, f);
    fwrite(pix, SW * SH * 4, 1, f);
    fclose(f);
}
/* a save state's file: "ZXST", version, the game's identity (its initial memory and code map: a slot written by another
 * game or release is refused), the size of what follows; the registers; then each block of state_blocks as it is in
 * memory. A new file renamed over the old one, never half written. */
static uint8_t *read_file(const char *path, long *len);
static unsigned music_at;   /* --music-at F NAME (test runs): the Music option to NAME (beeper, synth, ay) at frame F, as F7 */
static int peek_at = -1;   /* --peek ADDR (test runs): a line "peek <frame> <byte>" each frame (a game's room, for its pictures) */
static char music_to[8];
typedef struct { void *p; size_t n; } StateBlock;
static const StateBlock state_blocks[] = {
    { mem + 0x4000, 0xC000 }, { &border, sizeof border }, { &audio_muting, sizeof audio_muting }, { &bg_phase, sizeof bg_phase },
    { px, sizeof px }, { px_id, sizeof px_id }, { px_base, sizeof px_base }, { px_cov, sizeof px_cov }, { px_batch, sizeof px_batch },
    { &batch, sizeof batch }, { &colour_batch, sizeof colour_batch }, { &in_colour, sizeof in_colour }, { cell_paper, sizeof cell_paper },
    { id_ink, sizeof id_ink }, { spr_work, sizeof spr_work }, { spr_shown, sizeof spr_shown }, { tint_old, sizeof tint_old },
    { tint_new, sizeof tint_new }, { tint_on, sizeof tint_on }, { cell_bg, sizeof cell_bg }, { cell_bg_on, sizeof cell_bg_on },
    { cell_under, sizeof cell_under }, { ay_r, sizeof ay_r }, { &ay_sel, sizeof ay_sel },
};
#define STATE_BLOCKS (sizeof state_blocks / sizeof state_blocks[0])
typedef struct { char magic[4]; uint32_t version, game, size; uint16_t w[12]; uint8_t b[4]; uint32_t rc; uint64_t t, next; } StateHead;
static uint32_t state_game(void) { return crc32(mem_init, sizeof mem_init) ^ crc32(codemap, sizeof codemap) * 3; }
#define STATE_LINES (game_bg_lines ? (uint32_t)sizeof bg_line : 0)
static uint32_t state_size(void) {   /* the blocks, then [bank]'s: paged in or not, and the 16K not in; then [backgrounds.lines]' */
    uint32_t n = 0;
    for (size_t i = 0; i < STATE_BLOCKS; i++) n += (uint32_t)state_blocks[i].n;
    return n + (game_bank_len ? 1 + (uint32_t)sizeof bank_other : 0) + STATE_LINES;
}
static void slot_path(int slot, const char *ext, char path[MAX_PATH]) {   /* "Alien 8.state1", ".state1.bmp" */
    char e[24];
    snprintf(e, sizeof e, ".state%d%s", slot, ext);
    video_own_file(e, NULL, path);
}
static int state_save(int slot, uint16_t ret) {
    char path[MAX_PATH], tmp[MAX_PATH];
    StateHead h = { { 'Z', 'X', 'S', 'T' }, 1, state_game(), state_size(),
                    { af.w, bc.w, de.w, hl.w, af2.w, bc2.w, de2.w, hl2.w, ix.w, iy.w, sp, ret }, { rI, R7, IFF, IM }, Rc, T, next_int };
    FILE *f;
    int ok;
    slot_path(slot, "", path);
    snprintf(tmp, MAX_PATH, "%.*s.tmp", MAX_PATH - 5, path);
    if ((f = fopen(tmp, "wb")) == NULL) return 0;
    ok = fwrite(&h, sizeof h, 1, f) == 1;
    for (size_t i = 0; i < STATE_BLOCKS && ok; i++) ok = fwrite(state_blocks[i].p, 1, state_blocks[i].n, f) == state_blocks[i].n;
    if (game_bank_len && ok) ok = fwrite(&bank_in, 1, 1, f) == 1 && fwrite(bank_other, 1, sizeof bank_other, f) == sizeof bank_other;
    if (ok) ok = fwrite(bg_line, 1, STATE_LINES, f) == STATE_LINES;
    if (fclose(f) != 0 || !ok || !MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) { remove(tmp); return 0; }
    state_plain = 1; render(); state_plain = 0;   /* the slot's picture: the game, no menu or toast (it is drawn again next frame) */
    slot_path(slot, ".bmp", path);
    if ((f = fopen(path, "wb")) != NULL) {
        BITMAPFILEHEADER fh = { 0x4D42, 0, 0, 0, sizeof fh + sizeof(BITMAPINFOHEADER) };
        BITMAPINFOHEADER ih = { sizeof ih, SW, -SH, 1, 32, BI_RGB };
        fh.bfSize = fh.bfOffBits + SW * SH * 4;
        fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f); fwrite(pix, SW * SH * 4, 1, f);
        fclose(f);
    }
    return 1;
}
/* 1 loaded (pc where it goes on), 0 no such slot, -1 not this game's or this build's (nothing changed) */
static int state_load(int slot) {
    char path[MAX_PATH];
    StateHead h;
    long len = 0;
    uint8_t *d;
    slot_path(slot, "", path);
    if ((d = read_file(path, &len)) == NULL) return 0;
    memcpy(&h, d, len >= (long)sizeof h ? sizeof h : 0);
    uint32_t no_lines = state_size() - STATE_LINES;   /* a slot saved before the lines were in it: they stay bright until the next room */
    uint32_t no_ay = game_bank_len ? 0 : no_lines - (uint32_t)(sizeof ay_r + sizeof ay_sel);   /* a slot saved by 0.4.5: all but the AY at the end */
    if (len < (long)sizeof h || memcmp(h.magic, "ZXST", 4) || h.version != 1 || h.game != state_game()
        || (h.size != state_size() && h.size != no_lines && h.size != no_ay) || len != (long)(sizeof h + h.size)) { free(d); return -1; }
    const uint8_t *q = d + sizeof h;
    size_t nb = h.size == no_ay ? STATE_BLOCKS - 2 : STATE_BLOCKS;
    memset(ay_r, 0, sizeof ay_r); ay_sel = 0;
    for (size_t i = 0; i < nb; i++) { memcpy(state_blocks[i].p, q, state_blocks[i].n); q += state_blocks[i].n; }
    if (game_bank_len) { bank_in = *q++; memcpy(bank_other, q, sizeof bank_other); q += sizeof bank_other; }
    bg_line_clear();
    if (h.size == state_size()) memcpy(bg_line, q, STATE_LINES);
    free(d);
    Pair *r[] = { &af, &bc, &de, &hl, &af2, &bc2, &de2, &hl2, &ix, &iy };
    for (int i = 0; i < 10; i++) r[i]->w = h.w[i];
    sp = h.w[10]; pc = h.w[11];
    rI = h.b[0]; R7 = h.b[1]; IFF = h.b[2]; IM = h.b[3];
    Rc = h.rc; T = h.t; next_int = h.next;
    nev = 0; nnotes = 0;   /* the sound of before: gone (a note or two) */
    nbev = 0; bev_c0 = border; memset(bmap, border, sizeof bmap);   /* the border: the state's */
    naye = 0; memcpy(ay.r, ay_r, sizeof ay.r);   /* the AY plays the state's registers */
    memset(voices, 0, sizeof voices); memset(sfx, 0, sizeof sfx);
    bg_last = -1;   /* the background goes where the state's is at once, no glide */
    ovl_pick();
    music_apply();   /* the flag as the Music option says now */
    return 1;
}
/* game.toml tape_saves (Elite's commander): what the game saves through the ROM's SA-BYTES and loads through
 * LD-BYTES goes to "<game>.tap" next to the exe, a TAP file (emulators open it). recomp.py hooks $04C6 and $0562,
 * past SA-BYTES' and LD-BYTES' PUSH of SA/LD-RET (both entries come there): the whole block at once, then the
 * ROM's own return. Carry set: done. Loads take the file's blocks in turn; past the last one a load fails and the
 * next starts again at the first, as a tape rewound. */
static long tape_pos;
static const char *tape_name(char *path) {
    const char *n = path;
    video_own_file(".tap", "tape.tap", path);
    for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') n = p + 1;
    return n;
}
void tape_save(void) {   /* A the flag byte, IX the start, DE the length */
    char path[MAX_PATH], s[MAX_PATH + 16];
    const char *name = tape_name(path);
    uint16_t n = rDE, a = rIX;
    uint8_t sum = rA, h[3] = { (uint8_t)(n + 2), (uint8_t)((n + 2) >> 8), rA };
    FILE *f = fopen(path, "ab");
    int ok = f != NULL && fwrite(h, 1, 3, f) == 3;
    for (uint16_t i = 0; ok && i < n; i++) { uint8_t b = mem[(uint16_t)(a + i)]; sum ^= b; ok = fputc(b, f) != EOF; }
    ok = ok && fputc(sum, f) != EOF;
    if (f && fclose(f)) ok = 0;
    snprintf(s, sizeof s, ok ? "Saved in %s" : "%s could not be written", name);
    toast_show(s);
    if (ok) { rIX = (uint16_t)(a + n); rDE = 0; rF |= 1; } else rF &= (uint8_t)~1;
}
void tape_load(void) {   /* A' the flag byte, carry' load (else verify), IX the start, DE the length */
    char path[MAX_PATH];
    uint8_t flag = af2.b.h, load = af2.b.l & 1, *d;
    long len = 0;
    int ok = 0;
    tape_name(path);
    if ((d = read_file(path, &len)) != NULL && tape_pos + 2 <= len) {
        long n = d[tape_pos] | d[tape_pos + 1] << 8, p = tape_pos + 2;
        tape_pos = p + n;
        if (n >= 2 && tape_pos <= len && d[p] == flag && n - 2 == rDE) {
            uint8_t sum = 0;
            for (long i = 0; i < n; i++) sum ^= d[p + i];
            ok = sum == 0;
            for (long i = 0; ok && i < rDE; i++) {
                uint16_t a = (uint16_t)(rIX + i);
                if (!load) ok = mem[a] == d[p + 1 + i];
                else if (a >= 0x4000) mem[a] = d[p + 1 + i];
            }
            if (ok) { rIX = (uint16_t)(rIX + rDE); rDE = 0; }
        }
    } else tape_pos = 0;   /* past the last block, or no file */
    free(d);
    if (ok) rF |= 1; else rF &= (uint8_t)~1;
}
/* [virtual_tape] (R-Type's levels): the game's own loader, called with IX the start and DE the length, takes the next
 * block of the tape (the blocks recomp.py kept from the player's tape at the build) with that length and the game's
 * flag, at once, as it would find it playing the tape on: a header of 18 bytes skips the levels' data; past the last
 * block the tape is rewound once. Carry set: loaded. Not in a save state: after one, the tape is past the level in
 * memory (ovl_pick), as it was. */
void vtape_load(void) {
    unsigned p = vtape_pos, laps = 0;
    rF &= (uint8_t)~1;
    while (game_vtape_len && laps < 2) {
        unsigned n;
        const unsigned char *b;
        if (p + 2 > game_vtape_len) { p = 0; laps++; continue; }
        n = game_vtape[p] | game_vtape[p + 1] << 8;
        b = game_vtape + p + 2;
        p += 2 + n;
        if (n == (unsigned)rDE + 2 && b[0] == game_vtape_flag) {
            for (unsigned i = 0; i < rDE; i++) {
                uint16_t a = (uint16_t)(rIX + i);
                if (a >= 0x4000) mem[a] = b[1 + i];
            }
            rIX = (uint16_t)(rIX + rDE);
            rDE = 0;
            rF |= 1;
            vtape_pos = p;
            ovl_pick();
            return;
        }
    }
}
int state_do(uint16_t ret) {   /* irq, at a frame's end: 1 goes on at pc (a state loaded) */
    char s[40];
    int req = state_req, r;
    state_req = 0;
    if (req == 1) {
        snprintf(s, sizeof s, state_save(state_slot, ret) ? "State saved in slot %d" : "Slot %d could not be saved", state_slot);
        toast_show(s);
        return 0;
    }
    r = state_load(state_slot);
    snprintf(s, sizeof s, r > 0 ? "Slot %d loaded" : r ? "Slot %d: another build's" : "Slot %d is empty", state_slot);
    toast_show(s);
    return r > 0;
}
static FILE *wav_out;   /* --wav FILE (test runs): the sound of every frame, beeper and instrument */
static uint32_t wav_bytes;
static void wav_header(void) {
    uint32_t h[11] = { 0x46464952, 36 + wav_bytes, 0x45564157, 0x20746D66, 16, 1 | 2 << 16, RATE, RATE * 4,
                       4 | 16 << 16, 0x61746164, wav_bytes };   /* RIFF, WAVE, fmt: PCM stereo 16 bit, data */
    fseek(wav_out, 0, SEEK_SET);
    fwrite(h, sizeof h, 1, wav_out);
}
void frame_end(void) {
    border_map();
    frame_no++;
    cheats_apply(-1);   /* the game may write those bytes back (a new game) */
    hiscore_frame();
    if (test_frames && wav_out) {
        int16_t buf[2 * SAMPLES];   /* left, right */
        audio_mix(buf);
        fwrite(buf, sizeof buf, 1, wav_out);
        wav_bytes += sizeof buf;
        if (frame_no >= test_frames) { wav_header(); fclose(wav_out); }
    }
    if (test_frames && shot_from && frame_no >= shot_from && frame_no < shot_frame) render();
    if (test_frames && (frame_no == shot_frame || (shot_every && frame_no >= shot_from && frame_no % shot_every == 0))) {
        int on = clash_on;   /* same frame, original and fixed colours */
        char orig[32], fix[32];
        sprintf(orig, shot_every ? "%u-orig" : "orig", frame_no);
        sprintf(fix, shot_every ? "%u-fix" : "fix", frame_no);
        clash_on = 0; render(); save_bmp(orig);
        clash_on = 1; render(); save_bmp(fix);
        clash_on = on;
    }
    if (test_frames && save_at && frame_no == save_at) state_req = 1;
    if (test_frames && music_at && frame_no == music_at)
        for (int n = 0; n < 3 && strcmp(ay_music ? "ay" : instr_names[instrument], music_to); n++) toggle_music();
    if (test_frames) {
        printf("%u %08x %04x %04x %04x %04x %04x %04x %04x %llu\n", frame_no, crc32(mem + 0x4000, 0xC000),
               rAF, rBC, rDE, rHL, rIX, rIY, rSP, (unsigned long long)T);
        if (peek_at >= 0) printf("peek %u %02x\n", frame_no, mem[peek_at]);
        if (frame_no >= test_frames) {
            for (int i = 0; report && i < 65536; i++)
                if (report[i][0] || report[i][2])
                    printf("R %04x %u %u %u %u\n", i, report[i][0], report[i][1], report[i][2], report[i][3]);
            for (int i = 0; watch && i < 65536; i++)
                if (watch[i][0]) printf("W %04x %u %u\n", i, watch[i][0], watch[i][1]);
            if (reads_data) printf("reads: %ld of %ld given, %ld missed, %ld synced\n", reads_pos, reads_n, reads_miss, reads_synced);
            FILE *f = dump_path ? fopen(dump_path, "wb") : NULL;   /* --dump: the 64K at the last frame */
            if (f) { fwrite(mem, 1, sizeof mem, f); fclose(f); }
            fflush(stdout);
            exit(0);
        }
        if (pad_in) { read_keys(); keep_taps(); return; }
        if (!test_in || fread(keyrow, 1, 8, test_in) != 8) memset(keyrow, 0x1F, 8);
        return;
    }
    audio_frame();
    render();
    present();
    audio_wait();
    pump();
    hold();
    read_keys();
    keep_taps();
}

/* the loader's "press a key" on the loading screen */
static void wait_key(void) {
    for (int pressed = 0; !pressed; ) {
        frame_no++;
        audio_frame();
        render();
        present();
        audio_wait();
        pump();
        hold();
        read_keys();
        for (int r = 0; r < 8; r++) pressed |= keyrow[r] != 0x1F;
        pressed |= kempston;
    }
}

/* --state FILE (test runs): the game from a moment of a recording, not from its start (private/scripts/rzx_state.py:
   64K of memory, then AF BC DE HL AF' BC' DE' HL' IX IY SP PC, I R IM IFF border, the T-state in the frame), to see the
   colour fix and the pictures where a whole game went, which random keys never reach */
static const char *state_path, *rzx_path;
static void set_state(const uint8_t *s) {   /* 64K of memory, then the registers */
    const uint8_t *h = s + 65536;
    memcpy(mem + 0x4000, s + 0x4000, 0xC000);   /* the RAM: a snapshot's ROM may be left out (zeros) */
    ovl_pick();
    Pair *p[] = {&af, &bc, &de, &hl, &af2, &bc2, &de2, &hl2, &ix, &iy};
    for (int k = 0; k < 10; k++) p[k]->w = (uint16_t)(h[2 * k] | h[2 * k + 1] << 8);
    sp = (uint16_t)(h[20] | h[21] << 8);
    pc = (uint16_t)(h[22] | h[23] << 8);
    rI = h[24]; Rc = h[25] & 0x7F; R7 = h[25] & 0x80; IM = h[26]; IFF = h[27]; border = h[28] & 7;
    T = h[29] | h[30] << 8 | (uint32_t)h[31] << 16 | (uint64_t)h[32] << 24;
}
static uint8_t *read_file(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    uint8_t *b = NULL;
    if (f && !fseek(f, 0, SEEK_END) && (*len = ftell(f)) > 0 && !fseek(f, 0, SEEK_SET) && (b = malloc((size_t)*len)) != NULL
        && fread(b, 1, (size_t)*len, f) != (size_t)*len) { free(b); b = NULL; }
    if (f) fclose(f);
    return b;
}
static void load_state(const char *path) {
    long len = 0;
    uint8_t *b = read_file(path, &len);
    if (!b || len < 65536 + 33) { fprintf(stderr, "--state %s: not a state file\n", path); exit(1); }
    set_state(b);
    free(b);
}

/* --rzx FILE (test runs): a recording replayed in the recompiled game (private/scripts/rzx_replay.py: a state as --state's,
   then the frames: R fetches, port readings). As SkoolKit's rzxplay: a frame runs until R has counted its fetches; then,
   interrupts on, the interrupt (from a HALT, past it); each IN reads the recording's next value. A frame that reads more
   or fewer values than recorded means the game went another way: the run stops and says so */
static void rzx_frame_end(void) {
    next_int = T + FRAME_T;   /* audio_mix: the frame that ended is the last FRAME_T T-states */
    frame_end();
    next_int = 0;             /* irq() after every instruction: rzx_irq counts */
}
static int rzx_next(void) {   /* the next frame with fetches (an empty one just ends): its count, -1 at the end */
    while (rzx_pos + 4 <= rzx_len) {
        const uint8_t *f = rzx_data + rzx_pos;
        int fc = f[0] | f[1] << 8, n = f[2] | f[3] << 8;
        rzx_in = rzx_pos + 4; rzx_in_end = rzx_in + n; rzx_pos = rzx_in_end; rzx_frame++;
        if (fc) return fc;
        rzx_frame_end();
    }
    return -1;
}
static void load_rzx(const char *path) {
    rzx_data = read_file(path, &rzx_len);
    if (!rzx_data || rzx_len < 65536 + 33) { fprintf(stderr, "--rzx %s: not a replay file\n", path); exit(1); }
    set_state(rzx_data);
    rzx_pos = 65536 + 33;
    rzx_on = 1;
    rzx_t0 = T - T % FRAME_T;   /* rzxplay starts from the recording's T-state in its frame */
    rzx_f0 = rzx_t0;
    int fc = rzx_next();
    if (fc < 0) { fprintf(stderr, "--rzx %s: no frames\n", path); exit(1); }
    rzx_end = Rc + (uint32_t)fc;
}
int rzx_irq(uint16_t ret) {
    if ((int32_t)(Rc - rzx_end) < 0) return 0;   /* the frame's fetches not all done */
    if (rzx_in < rzx_in_end) {
        fprintf(stderr, "rzx: frame %u left %ld of its port readings unread: out of step with the recording\n", rzx_frame,
                rzx_in_end - rzx_in);
        exit(1);
    }
    int taken = 0;
    rzx_f0 = rzx_t0;
    rzx_t0 = T;   /* rzxplay: T-states from 0 at each frame, the interrupt's then counted in it */
    if (IFF) {   /* before the frame's end, as rzxplay's state when it stops (--dump then matches rzx_state.py's) */
        push(ret); Rc++; IFF = 0; taken = 1;
        if (IM == 2) { pc = rd16((uint16_t)(rI << 8 | 0xFF)); T += 19; } else { pc = 0x38; T += 13; }
    }
    rzx_frame_end();
    if (state_req) {   /* --save-at in a replay: a state as a played game's at its frame's end, its next frame from here */
        next_int = T + FRAME_T;
        state_do(taken ? pc : ret);
        next_int = 0;
    }
    int fc = rzx_next();
    if (fc < 0) {   /* the recording is over: the run ends here, its sound and pictures written */
        printf("rzx: the recording ends at frame %u\n", frame_no);
        test_frames = frame_no + 1;
        rzx_frame_end();
    }
    rzx_end = Rc + (uint32_t)fc;
    return taken;
}

int main(int argc, char **argv) {
    int check_shaders = 0, border_arg = -1, given = 0, load_slot = 0, loaded = 0;   /* given: --clash 1, --fullscreen 2, --bg 4, --music 8, --stereo 16 */
    ct_init();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--test") && i + 1 < argc) test_frames = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) test_in = fopen(argv[++i], "rb");
        else if (!strcmp(argv[i], "--pad") && i + 1 < argc) pad_in = fopen(argv[++i], "rb");
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) state_path = argv[++i];
        else if (!strcmp(argv[i], "--rzx") && i + 1 < argc) rzx_path = argv[++i];
        else if (!strcmp(argv[i], "--load-state") && i + 1 < argc) load_slot = atoi(argv[++i]);   /* the launcher: go on from it */
        else if (!strcmp(argv[i], "--save-at") && i + 1 < argc) save_at = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--music-at") && i + 2 < argc) {
            music_at = (unsigned)atoi(argv[++i]);
            snprintf(music_to, sizeof music_to, "%s", argv[++i]);
        }
        else if (!strcmp(argv[i], "--peek") && i + 1 < argc) peek_at = (int)strtol(argv[++i], NULL, 0) & 0xFFFF;
        else if (!strcmp(argv[i], "--reads-log") && i + 1 < argc) reads_log = fopen(argv[++i], "wb");
        else if (!strcmp(argv[i], "--reads-sync") && i + 1 < argc) {
            long len = 0;
            sync_data = read_file(argv[++i], &len);
            if (sync_data && len >= 2) {
                sync_len = sync_data[0] | sync_data[1] << 8;
                sync_n = (len - SYNC_HEAD) / (4 + sync_len);
            }
        }
        else if (!strcmp(argv[i], "--reads-at") && i + 2 < argc) {
            reads_shift_at = atol(argv[++i]);
            reads_shift = atol(argv[++i]);
        }
        else if (!strcmp(argv[i], "--reads") && i + 1 < argc) {
            reads_data = read_file(argv[++i], &reads_n);
            reads_n = reads_data ? reads_n / 7 : 0;
        }
        else if (!strcmp(argv[i], "--check-shaders")) check_shaders = 1;
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump_path = argv[++i];
        else if (!strcmp(argv[i], "--report")) report = calloc(65536, sizeof *report);
        else if (!strcmp(argv[i], "--watch") && i + 2 < argc) {   /* trace builds: W <pc> <writes> <bits set> */
            watch_lo = (uint16_t)strtol(argv[++i], NULL, 0);
            watch_hi = (uint16_t)strtol(argv[++i], NULL, 0);
            watch = calloc(65536, sizeof *watch);
        }
        else if (!strcmp(argv[i], "--clash")) clash_on = 1, given |= 1;   /* start with the colour clash fix on */
        else if (!strcmp(argv[i], "--fullscreen")) start_full = 1, given |= 2;
        else if (!strcmp(argv[i], "--bg")) bg_on = 1, given |= 4;   /* start with the background on */
        else if (!strcmp(argv[i], "--no-contention")) contention = 0;   /* tests: verify.py against SkoolKit's Simulator */
        else if (!strcmp(argv[i], "--stereo")) stereo = 1, given |= 16;   /* start with Stereo on (--wav: tests) */
        else if (!strcmp(argv[i], "--bezel") && i + 1 < argc) bezel_file = argv[++i];   /* a frame at full screen (QOI) */
        else if (!strcmp(argv[i], "--cheat") && i + 1 < argc) {   /* cheat N (from 0) on */
            int n = atoi(argv[++i]);
            if (n >= 0 && n < cheat_count()) cheat_on[n] = 1;
        }
        else if (!strcmp(argv[i], "--hiscore")) hs_test = 1;   /* [hiscore] in a test run too (its .hiscore next to the exe) */
        else if (!strcmp(argv[i], "--menu") && i + 1 < argc) {   /* --shot: the menu on item N (the cheats' page from M_BACK) */
            menu_on = 1; menu_sel = atoi(argv[++i]); menu_page = menu_sel >= M_SHADE ? 2 : menu_sel >= M_BACK;
            help_on = menu_sel == M_KEYS;   /* on Keys and controller: its page (F1) */
        }
        else if (!strcmp(argv[i], "--border") && i + 1 < argc && border_from(argv[i + 1]) >= 0)
            border_arg = border_from(argv[++i]);   /* full, mini, none (else zxrecomp.ini, else mini) */
        else if (!strcmp(argv[i], "--music") && i + 1 < argc) {   /* start with the music on an instrument */
            given |= 8;
            for (int k = 0; k < INSTRUMENTS; k++)
                if (!strcmp(argv[i + 1], instr_names[k])) instrument = k;
            ay_music = !strcmp(argv[i + 1], "ay") && game_bank_len;
            i++;
        }
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) {
            if ((wav_out = fopen(argv[++i], "wb")) != NULL) wav_header();
        }
        else if (!strcmp(argv[i], "--shot") && i + 2 < argc) {
            shot_frame = (unsigned)atoi(argv[++i]);
            shot_prefix = argv[++i];
        }
        else if (!strcmp(argv[i], "--shot-from") && i + 1 < argc) shot_from = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot-every") && i + 2 < argc) {
            shot_every = (unsigned)atoi(argv[++i]);
            shot_prefix = argv[++i];
        }
        else if (!strcmp(argv[i], "--trace") && i + 2 < argc) {
            trace_from = (unsigned)atoi(argv[++i]);
            trace_to = (unsigned)atoi(argv[++i]);
        }
    }
    if (check_shaders) {
        open_window();
        if (!gl_ok) { printf("OpenGL 2 not available\n"); return 1; }
        return video_check();
    }
    for (int v = 0; v < 256; v++) {
        int p = v ^ v >> 4;
        p ^= p >> 2; p ^= p >> 1;
        sz53p_tab[v] = (uint8_t)((v & 0xA8) | (v ? 0 : 0x40) | (p & 1 ? 0 : 0x04));
    }
    memset(keyrow, 0x1F, 8);
    game_init();
    bank_reset();
    if (test_frames && state_path) load_state(state_path);
    if (test_frames && rzx_path) load_rzx(rzx_path);
    if (load_slot >= 1 && load_slot <= STATE_SLOTS) {   /* the launcher's "go on from": the game starts where it was saved */
        char t[40];
        state_slot = load_slot;
        loaded = state_load(load_slot) > 0;
        snprintf(t, sizeof t, loaded ? "Slot %d loaded" : "Slot %d could not be loaded", load_slot);
        toast_show(t);
    }
    hs_on = game_hiscore[0][1] && (!test_frames || hs_test);
    if (hs_on) {
        atexit(hiscore_flush);
        if (!game_hiscore_hook) hiscore_restore();   /* else at restore_at, after the game's own clear */
    }
    bev_c0 = border; memset(bmap, border, sizeof bmap);   /* the border's log starts from the game's first colour */
    if (!loaded) {   /* a state has its own */
        next_int = T / FRAME_T * FRAME_T;
        if (T >= next_int + INT_LEN) next_int += FRAME_T;
    }
    if (rzx_on) next_int = 0;   /* a replay's frames end by R count (rzx_irq) */
    if ((!test_frames || shot_frame || shot_every || save_at) && !loaded)
        for (int c = 0; c < 768; c++) colour_cell(c, mem[0x5800 + c]);   /* clash fix starts from the initial screen */
    if (test_frames && (shot_frame || shot_every)) load_backgrounds();   /* --bg in shots: at the Spectrum's resolution */
    if (border_arg >= 0) border_px = border_arg;   /* shots too */
    if (!test_frames) {
        char name[16];
        load_backgrounds();
        if (border_arg >= 0) {}
        else if (video_ini_get("border", name, sizeof name) && border_from(name) >= 0) border_px = border_from(name);
        if (video_ini_get("rumble", name, sizeof name)) rumble_on = strcmp(name, "off") != 0;
        /* what the game's menu (or F3, F4, F7, F11) last chose, unless the command line says: the launcher writes these
           too before it starts the game, and takes the game's choices back after (2026-12-10: they were not kept) */
        if (!(given & 1) && video_ini_get("clash", name, sizeof name)) clash_on = !strcmp(name, "on");
        if (!(given & 2) && video_ini_get("fullscreen", name, sizeof name)) start_full = !strcmp(name, "on");
        if (!(given & 4) && video_ini_get("bg", name, sizeof name)) bg_on = !strcmp(name, "on");
        if (!(given & 16) && video_ini_get("stereo", name, sizeof name)) stereo = !strcmp(name, "on");
        if (!(given & 8) && video_ini_get("music", name, sizeof name)) {
            for (int k = 0; k < INSTRUMENTS; k++)
                if (!strcmp(name, instr_names[k])) instrument = k;
            ay_music = !strcmp(name, "ay") && game_bank_len;
        }
        music_apply();
        open_window();
        if (start_full) toggle_fullscreen();
        open_audio();
        if (game_wait_key && !loaded) wait_key();
    }
    z80_run();
    return 0;
}
