/* tp_gool.h - runs the things of a Crash Bandicoot 1 level: crates, doors, robots, platforms, fruit (tp_gool.c). */
#ifndef TP_GOOL_H
#define TP_GOOL_H
#include <stdint.h>

/* ---- what the level brings along: the block "TPTH" at the end of its scenery file (tools/levels/tp_crashthings.py) ---- */
typedef struct {
    uint32_t type, klass, stack, events;     /* its number, its class; where its stack begins; the first of its start states */
    uint32_t code, codes, pool, pools;       /* into words */
    uint32_t event, event_all;               /* into halves: by event, then by subtype, the state */
    uint32_t state, states;
    uint32_t shown, shown_all;               /* into halves: a place in its list of pictures -> which one */
    uint32_t zero[2];
} go_program;
typedef struct { uint32_t flags, blocks; uint16_t program, event, each, main; } go_state;          /* a state of a program; 0x3FFF: no such code */
typedef struct { uint32_t kind, frames, first, parts; } go_picture;    /* kind 1: models (frames); 2: a flat picture (sprites); 5: several (parts) */
typedef struct { int32_t off[3], box[6], center[3]; uint32_t model, point, points, colored; } go_frame;
typedef struct { uint8_t at[3]; int8_t way[3]; } go_point;             /* a corner; its normal, or its color */
typedef struct { int32_t scale[3]; uint32_t polygon, polygons, zero; } go_model;
typedef struct { uint16_t v[3], texture; uint8_t color[3], how; } go_polygon;                      /* how: 1 no light, 2 seen from both sides */
typedef struct { uint32_t texture; uint8_t color[4]; } go_sprite;
typedef struct { uint32_t texture; uint8_t color[4]; int16_t x1, y1, x2, y2; } go_part;
typedef struct { int32_t at[3], size[3]; uint32_t flags; int32_t water; uint32_t thing, things, beside, besides; int16_t light[2][24]; } go_zone;    /* flags: a zone's, and at 16 its crates'; light: the things', Crash's */
typedef struct { uint32_t place; uint16_t flags, id, length; int16_t turn[3]; uint8_t type, subtype, group, zero; uint16_t zone, zero2; } go_thing;
typedef struct { int32_t at[3]; } go_place;
typedef struct { uint32_t at, bytes; } go_sound;

typedef struct {
    float at[3], from[3], scale;             /* Crash's place `from` is Treasure Planet's `at` */
    uint32_t level;                          /* Crash's number of it */
    const go_program *program; uint32_t programs;
    const int32_t *word; uint32_t words;
    const uint16_t *half; uint32_t halves;
    const go_state *state; uint32_t states;
    const go_picture *picture; uint32_t pictures;
    const go_frame *frame; uint32_t frames;
    const go_point *point; uint32_t points;
    const go_model *model; uint32_t models;
    const go_polygon *polygon; uint32_t polygons;
    const go_sprite *sprite; uint32_t sprites;
    const go_part *part; uint32_t parts;
    const go_zone *zone; uint32_t zones;
    const go_thing *thing; uint32_t things;
    const go_place *place; uint32_t places;
    const uint16_t *beside; uint32_t besides;
    const go_sound *sound; uint32_t sounds;  /* the last one: the instruments' samples */
    const uint8_t *sample; uint32_t samples;
    const uint8_t *voices; uint32_t voices_bytes;
    const uint8_t *notes; uint32_t notes_bytes;
} go_level;

int go_open(go_level *l, const void *block, uint32_t bytes, uint32_t textures);    /* 0: not a block this version can use */

/* ---- the objects ---- */
#define GO_OBJECTS 160                       /* at a time; the first is the player */
#define GO_WORDS   168                       /* an object's numbers, then its stack */
#define GO_IDS     1024
#define GO_GLOBALS 128

/* an object's numbers, as the programs count them. Places are in 1/256 of Crash's units, 4096 is a full turn and full size */
enum { GO_SELF, GO_PARENT, GO_SIBLING, GO_CHILDREN, GO_CREATOR, GO_PLAYER, GO_COLLIDER, GO_INTERRUPTER,
       GO_X, GO_Y, GO_Z, GO_PITCH, GO_HEADING, GO_ROLL, GO_SIZE, GO_SPEED = 17, GO_TURN_BY = 20, GO_AIM, GO_AIM_PITCH, GO_MISC,
       GO_A = 26, GO_B, GO_C, GO_SUBTYPE, GO_ID, GO_SP, GO_PC, GO_FP, GO_EACH, GO_ANSWER, GO_FIRST, GO_RESULT,
       GO_SEEN = 39, GO_SINCE, GO_WAIT, GO_SHOWN, GO_FRAME, GO_THING, GO_ON_PATH, GO_PATH, GO_FLOOR, GO_FLAGS, GO_PACE, GO_SAFE, GO_SAFE_SINCE,
       GO_LANDED, GO_LANDED_AT, GO_DEPTH, GO_LAST_EVENT, GO_PITCH_BY = 57, GO_CORE, GO_VOICE, GO_PATH_WIDE = 61 };

/* status B, what it wants done for it */
#define GO_B_TOUCH   0x10                    /* meets the player */
#define GO_B_HIDDEN  0x100
#define GO_B_SCREEN  0x200                   /* its place is on the screen, not in the level */
#define GO_B_SIDES   0x10000                 /* solid from the side */
#define GO_B_TOP     0x20000                 /* ...and from above */
#define GO_B_STAND   0x400000                /* always to stand on */
#define GO_B_BUMP    0x8000000               /* feels a head from below */

typedef struct {
    int32_t alive, born;                     /* alive: 2 on its way to a counter on the screen; born: which object of this place it is */
    int32_t box[6];                          /* around its place */
    int32_t program, other, zone, state;     /* other: whose program the state runs */
    int32_t color[24];                       /* its light */
    int32_t r[GO_WORDS];
} go_object;

/* everything that changes, in words */
typedef struct {
    go_object o[GO_OBJECTS];
    int32_t list[8];                         /* the first object of each */
    int32_t global[GO_GLOBALS];
    int32_t id[GO_IDS / 4], id_saved[GO_IDS / 4];       /* a byte a thing: 1 is there, 2 done with, 4 and 8 as its program likes */
    int32_t now, time, seed, born, zone;
    int32_t awake[4];                        /* a bit a zone */
    int32_t pile_top, pile_thing, pile_high; /* the crate spawned last: the next may stand on it */
    int32_t saves, ended;
    int32_t close[4];                        /* the player's zone and those beside it: all that Crash himself would have there */
} go_world;

/* what the engine needs from the game; from: an object's number */
typedef struct {
    int  (*event)(int from, int event, const int32_t *args, int n);    /* something happens to the player: 1 taken, 0 not */
    int  (*floor)(const int32_t at[3], int32_t *high);                 /* the ground under a place, 0: none */
    int  (*sound)(int from, int sound, int volume);                    /* -> its voice */
    void (*sound_set)(int from, int what, int value, int voice);
    void (*quiet)(int from);                 /* it is gone */
    void (*song)(int number);                /* 3: the mask's, less: the level's, -1: fades out */
    void (*save)(int from);                  /* a checkpoint */
    void (*restart)(void);
    void (*leave)(int level);
    void (*trouble)(const char *what, int from, int a, int b);
} go_game;

void go_start(const go_level *l, go_world *w, const go_game *g);       /* a fresh world, no things yet */
void go_resume(const go_level *l, go_world *w, const go_game *g);      /* one that was saved */
void go_step(void);                          /* a thirtieth of a second. The player's numbers are up to date */
void go_restart(void);                       /* the player starts again at the last checkpoint */
int  go_event(int from, int to, int event, int n, const int32_t *args);          /* -> from's GO_RESULT */
int  go_new(int parent, int type, int subtype, int n, const int32_t *args);      /* a new thing, child of another -> its number, -1: none */
int  go_close(int i);                        /* its zone is the player's or beside it: it can be heard */
void go_stands_on(int i);                     /* the player stands on it: he touches it, a hair above it too */
void go_box(int i, int32_t box[6]);          /* where it is, turned */
int  go_link(int32_t v);                     /* the object a number points to, -1: none */
const go_picture *go_shows(int i, uint32_t *frame);                    /* NULL: nothing */
int  go_sine(int turn);
int  go_turn_to(int x, int z);
extern int g_go_steps;                       /* instructions in the last step */

/* ---- how they look (tp_goolview.c) ---- */
typedef struct { float eye[3], right[3], up[3]; } go_view;             /* the camera, in Treasure Planet */
typedef struct { uint16_t v[3], texture; uint32_t color[3]; uint8_t half, away; } go_triangle;     /* half: 1, the lower one of a square; away: seen from behind */
/* object i's picture -> its triangles; their corners' places */
int  go_mesh(const go_level *l, const go_world *w, int i, const go_view *view, float (*place)[3], int places, go_triangle *t, int triangles, int *corners);
void go_to_game(const go_level *l, const float crash[3], float at[3]);   /* a place in Crash, in 1/256 units -> in Treasure Planet */
void go_to_crash(const go_level *l, const float at[3], int32_t crash[3]);  /* ...and back */

#endif
