/* zxrecomp: Z80 state and instruction helpers used by the generated code.
 * Flags, T-states and the R register follow SkoolKit's simulator
 * (skoolkit/simulator.py, simtables.py), which verify.py runs as the reference. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>     /* game.toml expressions ([audio.notes] pitches) */
typedef union { uint16_t w; struct { uint8_t l, h; } b; } Pair;
extern Pair af, bc, de, hl, ix, iy, af2, bc2, de2, hl2;
extern uint16_t sp, pc;
extern uint8_t rI, R7, IFF, IM;
extern uint32_t Rc;                 /* R register: bits 0-6 counted here, bit 7 kept in R7 */
extern uint64_t T, next_int;        /* T-states since start, start of the next interrupt */
extern uint8_t mem[65536];
extern uint8_t sz53p_tab[256];

/* generated per game by recomp.py */
extern const char game_title[];
extern const int game_wait_key;
extern const int game_joystick;              /* 0 Kempston, 1 Sinclair 1, 2 Sinclair 2, 3 Cursor, 4 keys */
int game_joy_key(int i);                     /* joystick 4: key for left, right, down, up, fire (row*8+bit, -2 none; 100 + bit: the Kempston's port) */
extern const int game_kempston;              /* port $1F is there: joystick 0, or 4 in a game that can be put on it */
extern const signed char game_pad_keys[10][2];   /* A B X Y LB RB START LT, right stick up, down: -1 fire, -2 none, row*8+bit (and a second key with it) */
extern const signed char game_pad_lt[18][2]; /* [pad.lt]: the keys (one or two) each button presses with the left trigger held: A B X Y
                                                LB RB START, D-pad up down left right, RT, L3, R3, right stick up down left right */
extern const char *const game_pad_lt_help[]; /* ... and what they do, shown while it is held; empty: no [pad.lt] */
typedef struct { const char *keys; signed char leave, stick[3]; } PadType;
extern const PadType game_pad_type[];        /* [[pad.type]]: the keys to choose from when the game waits for a number or a name; the one that leaves (-2 none);
                                                with no keys, those of the stick's left and right and of A then ("press any key") */
extern int pad_asked;                        /* ... its number, set by its "at" instructions since the last frame */
int kb_typing(void);                         /* the keyboard on the screen, or a row of keys, is up */
int kb_delete(void);                         /* ... delete = { do, goto }: CAPS SHIFT + 0 has just been pressed */
void taps_wait(int once);                    /* [taps]: the game starts waiting before its next look at the keys */
void taps_read(void);                        /* ... it has looked */
int taps_now(void);                          /* ... a key has been pressed meanwhile */
int game_pad_typing(void);                   /* which of them it waits for now, from 1; 0 none */
extern const int game_pad_fourway;           /* [pad] fourway: one stick axis at a time (games that check up/down first) */
extern const uint8_t mem_init[65536], codemap[65536];
extern const int game_clash;                 /* 1: game.toml has [clash] (colour clash fix) */
extern const int game_clash_hide;            /* [clash] hide: a cell with its ink as its paper hides every pixel */
extern const int game_clash_repaint;         /* [clash] repaint: a new paper takes back the sprites' own colours */
extern const int game_clash_show;            /* [clash] show: ink-as-paper cells show the pixels with their own colour */
extern const int game_clash_masked;          /* [clash.masked]: solid sprites the game cuts behind its scenery, shown whole */
void clash_unmasked(uint16_t a, int n);
void clash_thin(uint16_t a, uint8_t m);
int clash_thinned(uint16_t a);
void clash_new_room(void);
uint8_t clash_byte(uint16_t a);              /* a sprite's byte, whole */
extern const int game_clash_solid;           /* [clash] solid: sprite_xor sprites in front, whole (their pixels lit where the XOR cleared them, their cover's inside opaque) */
extern const int game_clash_whole;           /* [clash] whole: with solid, the id whole on things of its own colour too (0: none) */
extern const int game_clash_front;           /* [clash] front: the sprite_xor id drawn whole and in front inside its cover (0: none) */
extern const int game_clash_cover_skip[4];  /* [clash] cover_skip: x, y, w, h where a sprite's cover hides no picture */
extern uint8_t clash_mode;                   /* while a [clash] instruction runs: 1 sprite_colour, 2 sprite_draw, 3 ignore, 4 sprite_bits, 5 blit, 6 erase, 7 sprite_xor, 8 scroll */
extern uint8_t clash_ink;                    /* attribute set by [clash.ink], used by sprite_draw */
extern uint8_t clash_keep;                   /* [clash.keep]: a value kept for a later [clash] expression */
extern uint8_t clash_erase;                  /* [clash.masked] erase: this store takes the sprite away */
extern uint8_t clash_id;                     /* [clash] sprite_id before sprite_xor instructions */
extern uint16_t clash_src;                   /* blit, scroll: where the byte comes from ([clash.src], else HL) */
extern const uint16_t game_clash_buffer[4];  /* [clash] buffer: pixels, attributes of the screen without sprites,
                                                rows, the frame buffer copied to the screen */
extern uint8_t clash_buffer;                 /* 1 while the screen shows that buffer (buffer_on / buffer_off) */
extern uint8_t clash_bits;                   /* mode 4: the sprite's own bits in the byte being written */
extern uint8_t clash_cover;                  /* mode 4: all the bits it covers there (its mask) */
extern int bg_phase;                         /* [backgrounds] on / off instructions set it, for select */
void clash_buffer_clear(void);               /* [clash] buffer_clear: the frame buffer is refilled */
void clash_buffer_shown(void);               /* buffer_on: the frame buffer is now on the screen */
int game_clash_buffer_when(void);            /* [clash] buffer_when: 0 = not now (e.g. a screen flash) */
extern const uint16_t game_cells[2];         /* [clash.cells]: the two maps of tiles (32 x 20 cells, 3 bytes) */
extern const uint16_t game_cells_sets;       /* [clash.cells]: the table of tile sets' addresses */
int game_cells_current(void);                /* [clash.cells]: which map is being drawn (0, 1) */
void cells_write(uint16_t a, uint8_t set);   /* [clash.cells] write: a cell's tile set about to be written at a */
void cells_draw(uint16_t scr, uint16_t att, uint8_t v);   /* [clash.cells] draw: a tile's byte v about to go to scr */
extern const int game_backgrounds;           /* [backgrounds]: number of images (backgrounds\N.bmp) */
int game_bg_transparent(void);               /* colours 0-7 (bit c) that show the background now */
int game_background(void);                   /* image for this frame, 0-based; -1 none */
int game_bg_tint(void);                      /* [backgrounds] tint: the Spectrum colour the picture takes now, as much as its alpha says; -1: no such thing */
extern const int game_bg_area[4];            /* the picture's window: x, y, w, h in screen pixels (the border is outside 0-255 x 0-191) */
extern const int game_bg_paper[4];           /* where paper of the transparent colours shows it ([backgrounds] area) */
extern const int game_bg_panel[3];           /* [backgrounds] panel: from screen row [0] down, the colours [1] (bit c) show it instead; [2]: its picture, put
    under every other one (-1: each has its own) */
extern const int game_bg_layers;             /* [backgrounds] layers: how many pictures are made of the file's (0: each is one of the file's own) */
extern const int game_bg_layer[][9];         /* and of what: a cut-out picture, the sky behind it, the sky's rows left out at the top, the light on the
    cut-out (r, g, b; 256: as it is), what is added to the sky (-1: nothing) and how far it is moved (x, y; Spectrum pixels) */
int game_bg_ink(int x, int y);                /* [backgrounds] ink: ink of the transparent colours shows it too (there) */
extern const int game_bg_border;             /* [backgrounds] border: the border inside the window shows it, whatever its colour */
extern const int game_bg_fill;               /* [backgrounds] fill: only what the area's top and sides reach through it shows it (an outline's inside stays) */
int game_bg_empty_cells(void);              /* [backgrounds] empty_cells: while it holds, only the 8 x 8 cells of one transparent colour show it (Saboteur II's tunnels) */
extern const int game_bg_fill_gap;
extern const int game_bg_fill_top;         /* the screen row it starts from: a panel above */
extern const int game_bg_clear;
extern const int game_bg_clear_area[4];     /* where (screen pixels): elsewhere all the paper shows it */
extern const int game_bg_dither_n;           /* [[backgrounds.dither]]: dot patterns repainted from the picture */
extern const unsigned short game_bg_dither_pat[]; /* each 4 x 4, a nibble a row, the top row first */
void game_bg_dither_from(int k, int *dx, int *dy);   /* pattern k's place in the picture now (its face may be another in another view) */
extern const int game_bg_dither_area[4];      /* x, y, w, h: where (screen pixels) */
extern const int game_bg_text[4];
extern const int game_bg_edge[4];
extern const int game_bg_lines, game_bg_line_dim;   /* [backgrounds.lines]: the scenery's lines, drawn at dim % of their colour */
void bg_line_mark(uint16_t a, uint8_t v);        /* a line's pixels written: screen byte a, its bits v */
void bg_line_clear(void);                        /* the screen cleared: no lines */             /* [backgrounds] edge = [x, y, w, h]: there, paper next to ink keeps its colour */             /* [backgrounds] text = [x, y, w, h]: there, cells of the font's characters keep their paper */
extern const int game_bg_dither_ink;         /* the dots' colour, when no figure has it: their strays by a figure or the edge join a face (-1: off) */
extern const int game_bg_dither_grow;        /* their edges: pixels next to one, within so many, take its picture */              /* [backgrounds] clear = r: only paper with none of the drawing within r pixels shows it, grown back by r */           /* [backgrounds] fill = n: openings of n pixels or less stop it too */
extern const int game_bg_size[2];            /* a picture's size in Spectrum pixels */
void game_bg_scroll(int *x, int *y);         /* top left corner of the part of the picture shown */
extern const int game_clash_keep_bg;         /* [clash] keep_bg: lit pixels with no colour of their own: the cell's ink as the fix last saw it */
extern const int game_bg_glide;             /* [backgrounds] glide: 0, placed there at once (no parallax) */
extern const int game_bg_moves;             /* [backgrounds] move_at: the picture follows the game's motion (bg_move), wrapping both ways */
extern const int game_bg_wrap_y;            /* [backgrounds] wrap_y: y wraps round too */
void bg_disc(int n, int x, int y, int r, int kind, uint32_t seed);   /* [[backgrounds.disc]] (spectrum.c): a planet or a sun there */
void bg_shown(void);                        /* show_at: the discs since the last one go on the screen */
void bg_filled(int buffer);                 /* filled_at: the game has just filled a disc (the sun) in its picture */
void bg_behind(int buffer);                 /* behind_at: what is in its picture now goes behind the shapes */
void bg_solid_begin(int buffer, int xored); /* [backgrounds.solid]: a shape of lines begins */
void bg_solid_line(int x0, int y0, int x1, int y1);   /* one of its lines, screen pixels */
void bg_row_shown(int addr);                /* a row of the game's picture goes to the screen at addr */
void bg_move(double turn, double dx, double dy);   /* move_at: turn radians round the area's centre, slide dx, dy screen pixels */
extern unsigned frame_no;                   /* the frames run so far (spectrum.c): for game.toml's expressions (Cyclone's waves) */
extern const int game_bg_sky[10];            /* [backgrounds.sky]: how many of the picture's stars twinkle; a shooting star every so many to so many
    seconds (0: none); how light the sky may be there (0-255); the pictures with it (bits); the rows it falls to, with a flash (0: it burns out);
    stars only above this row (0: anywhere); what is darker than this hides the falling one (0: nothing) */
typedef struct { unsigned char kind, tint; float v[7]; } BgLife;   /* [backgrounds] lamp, beam, traffic, ray, glints, motes, fireflies, shine, drip, flame, steam (recomp.py life_of, spectrum.c); v[6]: a lamp's pictures */
extern const BgLife game_bg_life[];
extern const int game_bg_life_n;
int game_bg_life_when(int i);   /* [backgrounds] when: entry i runs only while it holds (1: always) */
int game_bg_traffic_behind(int n, int pic, float x, float y);   /* [backgrounds] traffic n's behind: hidden at this picture
    pixel of picture pic (something nearer painted there: Bruce Lee's pagoda) */
typedef struct { unsigned char ink, tint; float w0, w1, h0, h1, ax, ay, r; } BgGlow;   /* [[backgrounds.glow]]: a halo behind each
    blob of ink-coloured pixels w0-w1 wide and h0-h1 high (Bruce Lee's lanterns), at ax, ay of it, radius r */
extern const BgGlow game_bg_glow[];
extern const int game_bg_glow_n;
extern const float game_bg_breath_every;    /* [backgrounds] breath: bubbles every so many seconds (0: none) */
int game_bg_breath(int *x, int *y);          /* from this screen pixel, now (0: none) */
int bg_below_ink(int x, int y, int top, int bottom, int ink);   /* for a hole's when: x, y below the game's line of that ink
    between rows top and bottom in its column (spectrum.c) */
int game_bg_hole(int x, int y, int *dx, int *dy);   /* [[backgrounds.hole]] at this screen pixel now: 1 its paper hides the picture,
                                                       2 it shows the picture's pixel dx, dy away instead, 0 neither */
extern const int game_icon_size;             /* [icon]: its 128-pixel image, RGBA, for Linux's window icon (Windows: */
extern const unsigned char game_icon[];      /* game.ico in the exe); 0: none */
extern const int game_audio;                 /* 1: game.toml has [audio] (F7: the music on an instrument) */
extern double audio_place[8];               /* [audio] place: places kept for a pan later */
void audio_pan(double place);                /* [audio] pan: where the sounds started from here come from */
extern const int game_stereo;                /* 1: the Stereo option does something (recomp.stereo_of) */
extern const int game_ay;                    /* 1: the AY chip at the 128K's ports ([audio] ay: IK+) */
extern const double game_ay_gain;            /* [audio] ay_gain: its level (IK+ 1; the Dizzy games, at full levels, lower) */
extern const float game_voice_pan[4];        /* each voice's place, -1 left to 1 right (recomp.stereo_pans) */
extern uint8_t audio_mute;                   /* while an [audio] mute instruction runs */
void audio_note(int voice, double hz, double len, int legato);   /* [audio.notes]: len in T-states */
void audio_sfx(int kind, double param);      /* [audio.effects]: 1 laser, 2 explosion, 3 big explosion, 4 rumble */
extern uint8_t audio_muting;                 /* between [audio] mute_on and mute_off */
extern const char *const game_help_keys[];   /* F1 help: the game's controls, NULL-terminated */
extern const char *const game_cheats[];      /* [[cheat]] names, NULL-terminated (menu items, 8 at most) */
extern const unsigned short game_cheat_pokes[][3];   /* cheat, address, value; cheat 0xFFFF ends it */
extern const unsigned short game_hiscore[][2];   /* [hiscore] bytes: address, length; length 0 ends it */
extern const int game_hiscore_hook;          /* 1: [hiscore] restore_at puts the record back, else before the game starts */
void hiscore_restore(void);                  /* [hiscore] restore_at: the record kept in hiscore.bin back in memory, once */
extern const int game_rumble;                /* 1: game.toml has [rumble] (the menu's Rumble) */
void rumble(int kind);                       /* [rumble]: the controller shakes: 1 a life lost, 2 a blow, 3 a blast */
void tape_save(void); void tape_load(void);  /* tape_saves: the ROM's SA-BYTES / LD-BYTES on "<game>.tap" (Elite) */
void vtape_load(void);   /* [virtual_tape]: the game's own loader takes the next block of that length (R-Type's levels) */
extern const unsigned char game_vtape[];      /* the tape's blocks for it: length, then flag, data, checksum */
extern const unsigned game_vtape_len;
extern const int game_vtape_flag;
extern const char *const game_help_pad[];    /* F1 help: what the controller does */
void game_init(void);
void z80_run(void);

/* machine runtime */
uint8_t io_in(uint16_t port);
void io_out(uint16_t port, uint8_t v);
void frame_end(void);
void bad_pc(uint16_t a);
void smc_hit(uint16_t a, uint8_t v);
int key_down(int code);   /* [skip]: a Spectrum key held (row * 8 + bit), the controller's presses too */
/* overlay (R-Type's levels): code that changes with the level loaded, one translation per version (recomp.py) */
extern const int game_ovl_count;
extern const uint16_t game_ovl_lo, game_ovl_hi;
extern const unsigned game_ovl_src[], game_ovl_len[];   /* each version's bytes, in game_vtape */
extern const uint8_t game_ovl_map[];   /* each version's code bytes, a bit each */
extern int ovl_cur;   /* the version in memory, from 1; 0: none */
/* [bank] (the Dizzy games' AY music): the 128K's bank the game pages in at $C000 with OUT $7FFD (its bytes from the tape),
 * its code translated on its own; game_bank_flag the game's 128K flag, set with the Music option on AY */
extern const unsigned game_bank_len;
extern const uint8_t game_bank_data[];
extern const int game_bank_page;
extern const uint16_t game_bank_flag;
extern const uint8_t game_bank_map[2048];
extern uint8_t bank_in;   /* the bank is paged in: from $C000 its bytes and its code */
uint8_t mem48(uint16_t a);   /* the 48K's byte, also while the bank is in */
void ovl_pick(void);
int ovl_code(uint16_t a);
void trace(uint16_t a);
void watch_write(uint16_t a, uint8_t v);   /* trace builds, --watch: who writes to a memory range */
extern uint16_t watch_lo, watch_hi;
void screen_write(uint16_t a, uint8_t v);    /* before every write to $4000-$5AFF (colour clash fix) */

#define FRAME_T 69888   /* 48K frame */
extern int rzx_on;   /* --rzx (test runs): a recording replayed; next_int stays 0, its frames end by R count (rzx_irq) */
#define INT_LEN (rzx_on ? 0 : 32)   /* T-states the interrupt line stays active (none in a replay) */
int rzx_irq(uint16_t ret);
extern int state_req;   /* save states: 1 save, 2 load, done at the frame's end in irq (state_do, spectrum.c) */
int state_do(uint16_t ret);
extern uint32_t rzx_end;   /* LD R,A (Mikie): a replay's frame still ends after its fetches, as rzxplay counts them */

/* ---- the ULA's contention (the user, 2026-12-13: timing as a real Spectrum's): while the ULA reads the screen the CPU
 * waits when it puts an address in $4000-$7FFF on the bus, or a port by its rule, as SkoolKit's CMIOSimulator models it.
 * recomp.py's ct_code adds up an instruction's waits at its start, from contention_table.py's bus cycles: CTB (CTB2 with
 * a path taken) ... CTE, with CTA an address worked out at run time, CTK one that always waits, CTN one that never does */
extern int contention;       /* 1; 0 with --no-contention (verify.py against SkoolKit's Simulator) */
extern uint8_t ct_delay[];   /* the wait at each T-state of the frame (0 outside the screen's lines) */
extern uint64_t rzx_t0;      /* a replay: the T-state its frame started at */
static inline uint32_t ct_time(void) { return rzx_on ? (uint32_t)(T - rzx_t0) : (uint32_t)(T % FRAME_T); }
#define CTB uint32_t d_ = 0; { uint32_t ct_ = ct_time(); if (contention && ct_ - 14313u < 42932u) {   /* 14312 < t < 57245 */
#define CTB2 uint32_t d_ = 0, d2_ = 0; { uint32_t ct_ = ct_time(); if (contention && ct_ - 14313u < 42932u) {
#define CTD(d) { uint8_t x_ = ct_delay[ct_]; d += x_; ct_ += x_; }
#define CTA(d, a, n) { if (((uint16_t)(a) & 0xC000) == 0x4000) CTD(d) ct_ += (n); }
#define CTK(d, n) { CTD(d) ct_ += (n); }
#define CTN(n) ct_ += (n);
#define CTIO(d, p) { uint16_t p_ = (uint16_t)(p); int c_ = (p_ & 0xC000) == 0x4000; \
    if (p_ & 1) { if (c_) { CTK(d, 1) CTK(d, 1) CTK(d, 1) CTK(d, 1) } else ct_ += 4; } \
    else { if (c_) CTK(d, 1) else ct_ += 1; CTK(d, 3) } }   /* bit 0 clear: the ULA's port, which always waits */
#define CTE } }

#define rA af.b.h
#define rF af.b.l
#define rB bc.b.h
#define rC bc.b.l
#define rD de.b.h
#define rE de.b.l
#define rH hl.b.h
#define rL hl.b.l
#define rIXH ix.b.h
#define rIXL ix.b.l
#define rIYH iy.b.h
#define rIYL iy.b.l
#define rAF af.w
#define rBC bc.w
#define rDE de.w
#define rHL hl.w
#define rIX ix.w
#define rIY iy.w
#define rAF2 af2.w
#define rBC2 bc2.w
#define rDE2 de2.w
#define rHL2 hl2.w
#define rSP sp
#define R_VALUE ((uint8_t)(R7 | (Rc & 0x7F)))
#define SZ53P(v) sz53p_tab[(uint8_t)(v)]
/* [clash.sprite_cover] helper: of the pixels from a sprite row's first set one to its last (row: up to 32 bits,
   byte 0 the rightmost), those in this byte: a silhouette for sprites drawn without a mask (Pyjamarama's Wally) */
static inline uint8_t clash_span(uint32_t row, int byte) {
    int hi = 31, lo = 0;
    uint32_t m;
    if (!row) return 0;
    while (!(row >> hi & 1)) hi--;
    while (!(row >> lo & 1)) lo++;
    m = (hi == 31 ? 0xFFFFFFFFu : (1u << (hi + 1)) - 1) & ~((1u << lo) - 1);
    return (uint8_t)(m >> (8 * byte));
}
/* [clash.sprite_cover] helper: the silhouette in byte i (0 the leftmost) of a sprite row of w bytes at a: from the
   row's first lit pixel to its last (the first Dizzy, drawn byte by byte with XOR) */
static inline uint8_t clash_span_at(uint16_t a, int w, int i) {
    int first = 0, last = w - 1;
    uint8_t m = 0xFF, k = 0xFF, b;
    if (clash_thinned(a)) return clash_byte((uint16_t)(a + i));
    while (first < w && !clash_byte((uint16_t)(a + first))) first++;
    if (first == w || i < first) return 0;
    while (!clash_byte((uint16_t)(a + last))) last--;
    if (i > last) return 0;
    if (i == first) for (b = clash_byte((uint16_t)(a + i)); !(b & 0x80); b <<= 1) m >>= 1;
    if (i == last) for (b = clash_byte((uint16_t)(a + i)); !(b & 1); b >>= 1) k <<= 1;
    return (uint8_t)(m & k);
}
/* [clash] helpers for sprites with no colour of their own (Pyjamarama's moving things take the cells' they
   cross): each byte of sprite id with pixels (bits) votes for the ink of the attribute under it (not where ink is
   paper), and clash_voted gives the most voted as an attribute byte (bright ink on black). Both return values,
   for [clash.ink] */
static uint16_t clash_votes[256][16];
static inline uint8_t clash_vote(uint8_t id, uint8_t bits, uint8_t attr) {
    if (id && bits && (attr & 7) != ((attr >> 3) & 7)) {
        uint16_t *v = clash_votes[id];
        if (++v[(attr & 7) | (attr & 0x40 ? 8 : 0)] == 0xFFFF)
            for (int i = 0; i < 16; i++) v[i] >>= 1;
    }
    return id;
}
static inline uint8_t clash_voted(uint8_t id) {
    int best = 7;
    for (int i = 0; i < 16; i++) if (clash_votes[id][i] > clash_votes[id][best]) best = i;
    return (uint8_t)((best & 7) | (best & 8 ? 0x40 : 0));
}
/* [clash.keep] in a game that puts each cell together in a buffer, its tiles one over the other, and gives it one colour (Travel
   with Trashman): clash_tile as a tile (8 bytes at a, attr its own colour) goes in, the front one first; clash_tiles(row) for
   the copy to the screen's [clash.sprite_bits]: the pixels of that row, each with its tile's ink (clash_dots);
   clash_tiles_none when the cell is done */
extern const uint8_t *clash_dots;   /* spectrum.c: the 8 pixels' own inks for the next sprite_bits store on the screen; NULL: clash_ink */
static uint8_t clash_cell[8][9];    /* a row's inks, then its pixels */
static inline uint8_t clash_tile(uint16_t a, uint8_t attr) {
    for (int y = 0; y < 8; y++) {
        uint8_t b = mem[(uint16_t)(a + y)] & (uint8_t)~clash_cell[y][8];
        for (int x = 0; x < 8; x++) if (b & 0x80 >> x) clash_cell[y][x] = attr;
        clash_cell[y][8] |= b;
    }
    return 0;
}
static inline uint8_t clash_tiles(int y) { clash_dots = clash_cell[y & 7]; return clash_cell[y & 7][8]; }
static inline uint8_t clash_tiles_none(void) { for (int y = 0; y < 8; y++) clash_cell[y][8] = 0; return 0; }
#define EX(a, b) do { uint16_t t_ = (a); (a) = (b); (b) = t_; } while (0)

#ifdef TRACE
#define TR(a) trace(a)
#else
#define TR(a)
#endif

/* ---- memory: writes to the ROM are ignored; rewriting translated code is an error ---- */
static inline void wr(uint16_t a, uint8_t v) {
    if (a < 0x4000) return;
    if (a < 0x5B00 || clash_mode == 4 || clash_mode == 6 || clash_mode == 10 || clash_mode == 13) screen_write(a, v);   /* 4, 6, 13: the frame buffer's sprite marks; 10: a tint */
    if (codemap[a] && mem[a] != v && (codemap[a] == 1 || ovl_code(a))) smc_hit(a, v);   /* 2: [overlay], the version's */
#ifdef TRACE
    if (a >= watch_lo && a < watch_hi) watch_write(a, v);
#endif
    mem[a] = v;
}
static inline uint16_t rd16(uint16_t a) { return (uint16_t)(mem[a] | mem[(uint16_t)(a + 1)] << 8); }
static inline void wr16(uint16_t a, uint16_t v) { wr(a, (uint8_t)v); wr((uint16_t)(a + 1), (uint8_t)(v >> 8)); }
static inline void push(uint16_t v) { sp -= 2; wr16(sp, v); }
static inline uint16_t pop(void) { uint16_t v = rd16(sp); sp += 2; return v; }

/* ---- interrupts: same acceptance rule as Simulator.run(interrupts=True) ---- */
static inline int irq(uint16_t ret) {      /* called when T >= next_int; 1 = jump to pc */
    if (rzx_on) return rzx_irq(ret);
    if (T >= next_int + INT_LEN) { next_int += FRAME_T; frame_end(); return state_req ? state_do(ret) : 0; }
    if (!IFF) return 0;
    push(ret); Rc++; IFF = 0;
    if (IM == 2) { pc = rd16((uint16_t)(rI << 8 | 0xFF)); T += 19; } else { pc = 0x38; T += 13; }
    return 1;
}
#define CHK(n) if (T >= next_int && irq(n)) goto dispatch
/* a HALT's own check: in a replay the interrupt returns past it (SkoolKit's rzxplay advances PC from a HALT) */
#define CHKH(n) if (T >= next_int && irq(rzx_on ? (uint16_t)((n) + 1) : (n))) goto dispatch
/* after EI: no interrupt on the Spectrum before the next instruction, but a replay's frame may end there (rzxplay) */
#define RZXCHK(n) if (rzx_on && irq(n)) goto dispatch
#define EICHK() if (T >= next_int + INT_LEN && !rzx_on) { next_int += FRAME_T; frame_end(); }

/* ---- 8-bit arithmetic ---- */
static inline void add_a(uint8_t n) {
    unsigned r = rA + n;
    rF = (uint8_t)((r & 0xA8) | ((uint8_t)r ? 0 : 0x40) | ((rA ^ n ^ r) & 0x10)
         | (((rA ^ n ^ 0x80) & (rA ^ r) & 0x80) >> 5) | (r >> 8));
    rA = (uint8_t)r;
}
static inline void adc_a(uint8_t n) {
    unsigned r = rA + n + (rF & 1);
    rF = (uint8_t)((r & 0xA8) | ((uint8_t)r ? 0 : 0x40) | ((rA ^ n ^ r) & 0x10)
         | (((rA ^ n ^ 0x80) & (rA ^ r) & 0x80) >> 5) | (r >> 8));
    rA = (uint8_t)r;
}
static inline void sub_a(uint8_t n) {
    unsigned r = (unsigned)rA - n;
    rF = (uint8_t)((r & 0xA8) | ((uint8_t)r ? 0 : 0x40) | ((rA ^ n ^ r) & 0x10)
         | (((rA ^ n) & (rA ^ r) & 0x80) >> 5) | 0x02 | ((r >> 8) & 1));
    rA = (uint8_t)r;
}
static inline void sbc_a(uint8_t n) {
    unsigned r = (unsigned)rA - n - (rF & 1);
    rF = (uint8_t)((r & 0xA8) | ((uint8_t)r ? 0 : 0x40) | ((rA ^ n ^ r) & 0x10)
         | (((rA ^ n) & (rA ^ r) & 0x80) >> 5) | 0x02 | ((r >> 8) & 1));
    rA = (uint8_t)r;
}
static inline void cp_a(uint8_t n) {        /* bits 5 and 3 come from the operand */
    unsigned r = (unsigned)rA - n;
    rF = (uint8_t)((r & 0x80) | ((uint8_t)r ? 0 : 0x40) | (n & 0x28) | ((rA ^ n ^ r) & 0x10)
         | (((rA ^ n) & (rA ^ r) & 0x80) >> 5) | 0x02 | ((r >> 8) & 1));
}
static inline void and_a(uint8_t n) { rA &= n; rF = SZ53P(rA) | 0x10; }
static inline void xor_a(uint8_t n) { rA ^= n; rF = SZ53P(rA); }
static inline void or_a(uint8_t n) { rA |= n; rF = SZ53P(rA); }
static inline uint8_t inc8(uint8_t v) {
    v++;
    rF = (uint8_t)((rF & 1) | (v & 0xA8) | (v ? 0 : 0x40) | ((v & 0x0F) ? 0 : 0x10) | (v == 0x80 ? 0x04 : 0));
    return v;
}
static inline uint8_t dec8(uint8_t v) {
    v--;
    rF = (uint8_t)((rF & 1) | 0x02 | (v & 0xA8) | (v ? 0 : 0x40) | ((v & 0x0F) == 0x0F ? 0x10 : 0) | (v == 0x7F ? 0x04 : 0));
    return v;
}
static inline void neg(void) { uint8_t n = rA; rA = 0; sub_a(n); }
static inline void daa(void) {
    uint8_t a = rA;
    int d = ((rF & 0x10) >> 2) | (rF & 3);  /* H, N, C */
    int c = (d & 1) || a > 0x99;
    int adj = ((d > 3 || (a & 15) > 9) ? 6 : 0) + (c ? 0x60 : 0);
    uint8_t r = (uint8_t)((d & 2) ? a - adj : a + adj);
    int h = (d > 5 && (a & 15) < 6) || (!(d & 2) && (a & 15) > 9);
    rF = (uint8_t)(SZ53P(r) | (h ? 0x10 : 0) | (d & 2) | c);
    rA = r;
}
static inline void cpl(void) { rA ^= 0xFF; rF = (uint8_t)((rF & 0xC5) | (rA & 0x28) | 0x12); }
static inline void scf(void) { rF = (uint8_t)((rF & 0xC4) | (rA & 0x28) | 0x01); }
static inline void ccf(void) { rF = (uint8_t)((rF & 0xC4) | (rA & 0x28) | ((rF & 1) ? 0x10 : 0x01)); }

/* ---- 16-bit arithmetic ---- */
static inline uint16_t add16(uint16_t a, uint16_t b) {
    unsigned r = (unsigned)a + b;
    rF = (uint8_t)((rF & 0xC4) | ((r >> 8) & 0x28) | (((a & 0xFFF) + (b & 0xFFF)) > 0xFFF ? 0x10 : 0) | (r >> 16));
    return (uint16_t)r;
}
static inline uint16_t adc16(uint16_t a, uint16_t b) {
    unsigned r = (unsigned)a + b + (rF & 1);
    uint16_t w = (uint16_t)r;
    rF = (uint8_t)((r >> 16) | (w ? 0 : 0x40) | (((a ^ b ^ w) >> 8) & 0x10)
         | ((~(a ^ b) & (a ^ w) & 0x8000) ? 0x04 : 0) | ((w >> 8) & 0xA8));
    return w;
}
static inline uint16_t sbc16(uint16_t a, uint16_t b) {
    unsigned c = rF & 1;
    uint16_t w = (uint16_t)(a - b - c);
    rF = (uint8_t)(0x02 | ((unsigned)a < b + c ? 1 : 0) | (w ? 0 : 0x40) | (((a ^ b ^ w) >> 8) & 0x10)
         | (((a ^ b) & (a ^ w) & 0x8000) ? 0x04 : 0) | ((w >> 8) & 0xA8));
    return w;
}

/* ---- rotates, shifts, bits ---- */
static inline void rlca(void) { rA = (uint8_t)(rA << 1 | rA >> 7); rF = (uint8_t)((rF & 0xC4) | (rA & 0x29)); }
static inline void rrca(void) { rA = (uint8_t)(rA >> 1 | rA << 7); rF = (uint8_t)((rF & 0xC4) | (rA & 0x28) | (rA >> 7)); }
static inline void rla(void) { uint8_t c = rA >> 7; rA = (uint8_t)(rA << 1 | (rF & 1)); rF = (uint8_t)((rF & 0xC4) | (rA & 0x28) | c); }
static inline void rra(void) { uint8_t c = rA & 1; rA = (uint8_t)(rA >> 1 | rF << 7); rF = (uint8_t)((rF & 0xC4) | (rA & 0x28) | c); }
static inline uint8_t rlc(uint8_t v) { v = (uint8_t)(v << 1 | v >> 7); rF = SZ53P(v) | (v & 1); return v; }
static inline uint8_t rrc(uint8_t v) { uint8_t c = v & 1; v = (uint8_t)(v >> 1 | v << 7); rF = SZ53P(v) | c; return v; }
static inline uint8_t rl(uint8_t v) { uint8_t c = v >> 7; v = (uint8_t)(v << 1 | (rF & 1)); rF = SZ53P(v) | c; return v; }
static inline uint8_t rr(uint8_t v) { uint8_t c = v & 1; v = (uint8_t)(v >> 1 | rF << 7); rF = SZ53P(v) | c; return v; }
static inline uint8_t sla(uint8_t v) { uint8_t c = v >> 7; v = (uint8_t)(v << 1); rF = SZ53P(v) | c; return v; }
static inline uint8_t sra(uint8_t v) { uint8_t c = v & 1; v = (uint8_t)((v & 0x80) | v >> 1); rF = SZ53P(v) | c; return v; }
static inline uint8_t sll(uint8_t v) { uint8_t c = v >> 7; v = (uint8_t)(v << 1 | 1); rF = SZ53P(v) | c; return v; }
static inline uint8_t srl(uint8_t v) { uint8_t c = v & 1; v >>= 1; rF = SZ53P(v) | c; return v; }
static inline void bit(int b, uint8_t v) {
    rF = (uint8_t)((rF & 1) | 0x10 | (v & 0x28) | ((v & (1 << b)) ? (b == 7 ? 0x80 : 0) : 0x44));
}
static inline void bit_xy(int b, uint8_t v, uint16_t m) { bit(b, v); rF = (uint8_t)((rF & 0xD7) | ((m >> 8) & 0x28)); }
static inline void rld(void) {
    uint8_t v = mem[rHL];
    wr(rHL, (uint8_t)(v << 4 | (rA & 0x0F)));
    rA = (uint8_t)((rA & 0xF0) | v >> 4); rF = SZ53P(rA) | (rF & 1);
}
static inline void rrd(void) {
    uint8_t v = mem[rHL];
    wr(rHL, (uint8_t)(rA << 4 | v >> 4));
    rA = (uint8_t)((rA & 0xF0) | (v & 0x0F)); rF = SZ53P(rA) | (rF & 1);
}
static inline void ld_a_ir(uint8_t v) {     /* P/V reads 0 if an interrupt is being accepted */
    rA = v;
    rF = (uint8_t)((v & 0xA8) | (v ? 0 : 0x40) | (IFF && T % FRAME_T >= INT_LEN ? 0x04 : 0) | (rF & 1));
}

/* ---- block instructions; return 1 while a repeating form must run again ---- */
static inline int clash_rep(int r) { clash_mode = 0; return r; }   /* [clash] mode around one LDIR step */
static inline int ldx(int inc, int rep, uint16_t at) {
    uint8_t v = mem[rHL], n;
    wr(rDE, v);
    rHL += inc; rDE += inc; rBC--;
    if (rep && rBC) { rF = (uint8_t)((rF & 0xC1) | ((at >> 8) & 0x28) | 0x04); return 1; }
    n = (uint8_t)(rA + v);
    rF = (uint8_t)((rF & 0xC1) | ((n & 0x02) << 4) | (n & 0x08) | (rBC ? 0x04 : 0));
    return 0;
}
static inline void outx(int inc) {   /* OUTI / OUTD, as SkoolKit's simulator: B goes down first, the port is BC */
    uint8_t v = mem[rHL], b = (uint8_t)(rB - 1);
    unsigned j;
    rB = b;
    io_out(rBC, v);
    rHL += inc;
    j = rL + v;
    rF = (uint8_t)((b & 0xA8) | (b ? 0 : 0x40) | (j > 0xFF ? 0x11 : 0) | (SZ53P((j & 7) ^ b) & 0x04) | ((v & 0x80) >> 6));
}
static inline int cpx(int inc, int rep, uint16_t at) {
    uint8_t v = mem[rHL];
    int cp = rA - v, hf = (rA & 15) < (v & 15), n;
    uint8_t f = (uint8_t)((cp & 0x80) | (hf ? 0x10 : 0) | 0x02 | (rF & 1));
    rHL += inc; rBC--;
    if (rep && cp && rBC) { rF = (uint8_t)(f | ((at >> 8) & 0x28) | 0x04); return 1; }
    n = cp - hf;
    rF = (uint8_t)(f | (cp ? 0 : 0x40) | ((n & 0x02) << 4) | (n & 0x08) | (rBC ? 0x04 : 0));
    return 0;
}
