/* tp_game.h - every game address, offset, flag and constant the plugins use, each with how we
 * know it (the routine that uses it). Modules use these names, never a bare game address.
 * Main RAM is 0x80000000-0x801FFFFF (KSEG0); the main program (SCUS_946.47) loads at 0x80010000,
 * level code and data (the "overlay") at TP_OVL_LO; our extra memory is Expansion 1 at 0x9F000000
 * (tp_mem.h). Coordinates: x, y horizontal, z up; positions are s16. Tables that patch game code
 * stay in the module that applies them. */
#ifndef TP_GAME_H
#define TP_GAME_H

/* ------------------------------------------------------------------ globals --
 * Many globals are gp-relative in the game's code (gp = the MIPS global pointer). */
#define TP_GP                0x800B3FD8u
#define TP_GAME_TICK         0x800B401Cu   /* u32 logic frame counter (gp+0x44; main loop 0x8001AFFC) */
#define TP_VBLANKS           0x800B03C8u   /* s32 screens shown since the start: VSync(-1) returns it */
#define TP_FRAME_TARGET      0x800B4030u   /* s32 the count frame_end (0x8001BCCC) waits for: the last picture's + 2 */
#define TP_MDEC_CALLBACK     0x800B2F20u   /* what Sony's library calls when the movie chip has sent a piece; 0 = nothing */
#define TP_MOVIE_STRIP_DONE  0x80051FE8u   /*   there from a movie's start (0x80052B20) to its end (0x80052678) */
#define TP_GAME_STATE        0x800B60B4u   /* u32: see TP_STATE_* (debug prints at 0x8001D048) */
#define TP_STATE_FLYCAM      3u            /*   developers' free camera */
#define TP_STATE_PROMPT      34u           /*   a button prompt or a menu is up (pause, Game Over) */
#define TP_STATE_PLAY        448u          /*   normal gameplay (0x1C0); the level start sets it
                                            *   (0x8001B348) before the level runs, so it reads
                                            *   play through a load */
#define TP_STATE_AIM         452u          /*   R1 held: first-person aim */
#define TP_STATE_TALK        465u          /*   conversation */
#define TP_REGION            0x800B6250u   /* u32 last region switch (debug prints) */
#define TP_LEVEL_CUR         0x800B494Cu   /* u32 current level slot, see TP_SLOT_* */
#define TP_EXIT_TYPE         0x800B4138u   /* u32 how the level is left (gp+0x160), exit handler
                                            * 0x8001D0DC: 14 = Level Soak, sticky ("view all
                                            * intermission sequences" code); 4 = to the credits */
/* The game's heap: permanent allocations grow up, temporary ones down; the gap between
 * them is what is free (allocator checks 0x80072420; "HEAP OVERFLOW" when they cross).
 * Level 1 runs with under 4 KB free. */
#define TP_HEAP_MARKS        0x800B6214u   /* the allocator's own numbers, up to the next: free bytes, both ends, */
#define TP_HEAP_MARKS_END    0x800B6244u   /*   where the ends were before, and the limits */
#define TP_HEAP_PERM_END     0x800B6230u   /* u32 end of permanent allocations (gp+0x2258) */
#define TP_HEAP_TEMP_START   0x800B6234u   /* u32 start of temporary allocations (gp+0x225C) */
#define TP_DRUBLOONS         0x800C4980u   /* u16 the player's drubloons */
#define TP_LEVEL_NEXT        0x800B4950u   /* u32 slot loaded when the current level exits */
#define TP_MENU_PAGE         0x800B4F24u   /* u32 current menu object, 0 = no menu open */
#define TP_DEMO_ACTIVE       0x800B4D58u   /* u32 "attract demo playing" (DEMO1.BIN 0x800EAC90) */

/* Level slots: 0 title, 1 hub, 2-4 attract demos, 5-18 Levels 1-14, 19 credits. */
#define TP_SLOT_NONE         0xFFFFFFFFu   /* while booting, before the title */
#define TP_SLOT_TITLE        0u
#define TP_SLOT_HUB          1u
#define TP_SLOT_DEMO1        2u
#define TP_SLOT_LEVEL1       5u
#define TP_SLOT_LEVEL14      18u
#define TP_SLOT_CREDITS      19u

/* The level table: one 0x54-byte record per slot. The game finds a slot's files (ISO paths,
 * with the LBA and size it caches once found) and its code here. */
#define TP_LEVEL_TABLE       0x800AA05Cu   /* slot 0's record */
#define TP_LR_SIZE           0x54u
#define TP_LR(slot)          (TP_LEVEL_TABLE + (uint32_t)(slot) * TP_LR_SIZE)
#define TP_LR_NAME           0x00u         /* char* "DEMO3" */
#define TP_LR_WAD            0x04u         /* char* "\\D1\\DEMO3.WAD;1", u32 LBA, u32 size */
#define TP_LR_INF            0x10u         /* likewise */
#define TP_LR_BIN            0x1Cu         /* likewise: the level's code */
#define TP_LR_ENTRY          0x28u         /* the code's entry point in its BIN */
#define TP_LR_MOVIE          0x34u         /* the intro movie's record, 0 = none: the level start
                                            * plays it (0x8001B3B4; docs/RESEARCH.md, intro movies) */
#define TP_LR_LPF            0x38u         /* char* the placement file inside the WAD */
#define TP_LR_TRACK          0x3Cu         /* the music: its track on the disc, 0 = none (0x8002CFE4 plays it) */
#define TP_LR_LOADING        0x44u         /* char* the loading screen */

/* ---------------------------------------------------------------- controller --
 * Raw pad halfword, active-low (a held button reads 0). Bit order is the PS1's. */
#define TP_PAD_RAW           0x800C6F30u
#define TP_JIM_STICK         0x800C42B0u   /* u8 x, y as Jim gets them, 0x80 in the middle; 0x54 to 0xAC counts as that */
#define TP_BTN_SELECT        0x0001u
#define TP_BTN_START         0x0008u
#define TP_BTN_UP            0x0010u
#define TP_BTN_RIGHT         0x0020u
#define TP_BTN_DOWN          0x0040u
#define TP_BTN_LEFT          0x0080u
#define TP_BTN_L2            0x0100u
#define TP_BTN_R2            0x0200u
#define TP_BTN_L1            0x0400u
#define TP_BTN_R1            0x0800u
#define TP_BTN_TRIANGLE      0x1000u       /* talk / glide; Crash: spin */
#define TP_BTN_CIRCLE        0x2000u       /* plasma shot */
#define TP_BTN_CROSS         0x4000u       /* jump */
#define TP_BTN_SQUARE        0x8000u       /* sword */

/* ----------------------------------------------------- developer debug options --
 * Option objects created at boot; each address holds a pointer, the value is at +4
 * (1 = on). From the developers' option list (pause menu, debug builds). */
#define TP_OPT_INVULN        0x800B603Cu
#define TP_OPT_DEBUG_INFO    0x800B6048u
#define TP_OPT_AMMO          0x800B604Cu
#define TP_OPT_NO_RACE_CLOCK 0x800B6050u
#define TP_OPT_ALL_LEVELS    0x800B605Cu
#define TP_OPT_VALUE         0x04u
/* The developers' option list itself (docs/RESEARCH.md, "Developer options"): entries of
 * 0x1C bytes linked both ways, created at boot. Each is entered as a button code at the
 * main menu; the names live in the title screen's code, so they read only there. */
#define TP_OPTE_NAME         0x00u   /* -> name (only while the title screen is loaded) */
#define TP_OPTE_CODE         0x08u   /* -> button masks, two per word (low half first), 0-terminated */
#define TP_OPTE_KIND         0x0Cu   /* 8 = on/off; 0xE for the 14-press master code */
#define TP_OPTE_CALLBACK     0x10u   /* run when entered (Level Soak, credits, +100 drubloons...) */
#define TP_OPTE_PREV         0x14u
#define TP_OPTE_NEXT         0x18u

/* ------------------------------------------------------------------- player --
 * Jim's player object (entity layout, see ENTITIES). Fields we use: */
#define TP_PLAYER            0x800C75B0u
#define TP_PLAYER_POS        (TP_PLAYER + 0x00u)   /* s16 x, y, z */
#define TP_PLAYER_FACE       (TP_PLAYER + 0x08u)   /* s16 x, y, z facing */
#define TP_PLAYER_PREV_POS   (TP_PLAYER + 0x60u)   /* s16 x, y, z: last frame (0x800C7610) */
#define TP_JIM_SHADOW        (TP_PLAYER + 0xD8u)   /* s16 x, y, z: where Jim's shadow lies (0x800C7688), while... */
#define TP_JIM_SHADOW_ON     0x800B5A64u           /* ...this is not 0 */
#define TP_PLAYER_ATT_LIST   (TP_PLAYER + 0x84u)   /* -> attachment list (0x800C7634) */
#define TP_ATT_ENTRY_SIZE    0x28u                 /*   entry: +0 instance, +4 animation record, +7 step */
#define TP_ATT_MAX           8u
/* Animation state block of the player object (+0x28): */
#define TP_ANIM              (TP_PLAYER + 0x28u)   /* 0x800C75D8 */
#define TP_ANIM_INST         (TP_ANIM + 0x00u)     /* u32 -> Jim's model instance */
#define TP_ANIM_SLOT         (TP_ANIM + 0x04u)     /* u8 animation slot playing */
#define TP_ANIM_FRAME2       (TP_ANIM + 0x07u)     /* u8 frame * 2 (+1 = half step) */
#define TP_ANIM_BUF          (TP_ANIM + 0x20u)     /* u32 -> decoded vertex buffer, 8 bytes per vertex */
/* Copies of Jim's position the game keeps (a teleport must write them all):
 * s16 copies at TP_PLAYER_POS, TP_PLAYER_PREV_POS and 0x800B5BA4; 20.12 fixed-point
 * copies at 0x800B5CA0 and 0x800B5BF8 (found by a RAM scan entering FlyCam). */
#define TP_JIM_POS_S16_3     0x800B5BA4u
#define TP_JIM_POS_FX_1      0x800B5CA0u
#define TP_JIM_POS_FX_2      0x800B5BF8u
#define TP_JIM_STATE         0x800B5DE4u   /* u32 what Jim does (docs/JIM_STATES.md) */
#define TP_JIM_ON_GROUND     0x60u
#define TP_JIM_IN_AIR        0x61u
#define TP_JIM_SLIDING       0x62u         /*   on a place too steep to stand on */
#define TP_JIM_AIR_SLASH     0x6Eu
#define TP_JIM_GROUND_SLASH  0x6Fu
#define TP_JIM_GLIDING       0x70u
#define TP_MOVE_FLAGS        0x800B5820u   /* u32 of the move that is being worked out; 0x20000: Jim's */
#define TP_MOVE_JIM          0x20000u
#define TP_JIM_CONTACTS      0x800B5808u   /* u16 what Jim's last move met; at 16 it ends where it began (0x80091774) */
#define TP_JIM_FLOOR         0x800B5DE8u   /* u32 what Jim touches: 4 a floor, 0x200 a steep place, 0x10 a wall */
#define TP_CAMERA_HEIGHT     0x800B429Cu   /* s32: the camera's height over what it looks at; FlyCam's exit lowers z by half of it */

/* Jim's animation slots (Square/Cross/... logged with the input logger). */
#define TP_SLOT_IDLE         5u
#define TP_SLOT_SWORD        72u           /* sword swing: 72 -> 68 -> 73 */
#define TP_SLOT_PLASMA       67u           /* plasma shot standing */

/* ---------------------------------------------------------------- instances --
 * A model instance (what draws a model). */
#define TP_INST_RADIUS       0x00u         /* u16 bounding radius */
#define TP_INST_NV           0x06u         /* u16 vertex count */
#define TP_INST_MODEL        0x08u         /* u32 -> FE07 model record */
#define TP_INST_TABLE        0x0Cu         /* u32 -> animation table (one record pointer per slot) */
#define TP_INST_TABLE_END    0x18u         /* u32 end of that table (Jim: also the buffer header) */

/* ------------------------------------------------------------- model records --
 * FE07 model record:
 *   +0x00 tag 0xFE070200
 *   +0x04 u16 texture entries, u16 colours
 *   +0x08 u8 first seam entry, u8 -, u8 parts, u8 seam entries used
 *   +0x10 u16,u16 bytes per frame (vertices*4)      +0x18 same
 *   +0x14 -> texture entries, 12 bytes each           +0x1C -> colours, 4 bytes: GPU cmd | B G R
 *   +0x20 48 pointers: 4 parts x 2 variants x 3 [start,end) lists:
 *         list 0 colour triangles (G3), 1 G3 + draw mode, 2 textured (GT3)
 * Triangle, 8 bytes: word0 bits 4-12 / 13-21 / 22-30 vertex indices, bit 31 cull back
 *   face; word1 bits 0-6 / 7-13 / 14-20 colour indices, bits 21-31 texture entry.
 * Seam table: 4-byte entries right after the last part's lists (end pointer of that
 * part's third list). The game copies screen positions through it every frame (body
 * -> attachments), so every model copy must carry it. */
#define TP_MODEL_TAG         0xFE070200u
#define TP_MODEL_COUNTS      0x04u
#define TP_MODEL_SEAMS       0x08u
#define TP_MODEL_PARTS       0x0Au
#define TP_MODEL_FRAME_BYTES 0x18u
#define TP_MODEL_TEXTURES    0x14u
#define TP_MODEL_COLOURS     0x1Cu
#define TP_MODEL_LISTS       0x20u
#define TP_MODEL_HEADER      0xE0u         /* header + 48 list pointers */
#define TP_MODEL_MAX_COLOURS 128u

/* ------------------------------------------------------- animation records --
 * FE03 record. The table points at the header word; the tag word sits just before it.
 *   -4  tag 0xFE03....
 *   +0  flags << 24 | ... | frame count (low 16 bits)
 *   +4  one pointer per frame (then, with flag bit 0, one root-motion word per frame)
 * Flags: 1 root motion, 2 Jim's compressed key+delta frames (header [Lx,Ly,Ry,Lz,Rz,bits]
 * then a bit stream), 4/5 raw frames (one word per vertex, x/y/z 10/11/11 bits; 5 loops).
 * Crash's blob uses raw keyframes: x bits 0-10, y 11-21, z 22-31, each x2. */
#define TP_REC_TAG_HI        0xFE03u

/* ------------------------------------------------------------------ entities --
 * Every enemy (and the player) is an entity. The game's list of them starts at
 * TP_ENTITY_HEAD (gp+0x24A8), next at +0x1C; it is walked each frame by the enemy
 * update 0x8007FD90. Breakables (crates, barrels, walls) are a second list with the
 * same layout for the fields below. Both lists are what Jim's sword test (0x8004EB7C)
 * checks. */
#define TP_ENTITY_HEAD       0x800B6480u
#define TP_BREAKABLE_HEAD    0x800B53D4u
#define TP_BREAKABLE_KINDS   0x800B542Cu   /* 12 bytes a kind: u16 radius, height, ... */
#define TP_PICKUP_LISTS      0x800C7910u   /* a list for each kind of pickup, of so many: */
#define TP_PICKUP_KINDS_N    0x800B5394u   /* (their place and next are where an entity's are) */
#define TP_ENT_POS           0x00u         /* s16 x, y, z */
#define TP_ENT_KIND          0x07u         /* u8 */
#define TP_ENT_FACE          0x08u         /* s16 x, y facing (4096 = 1); a breakable is drawn larger or smaller by it, */
#define TP_ENT_UP            0x14u         /* s16 and higher or lower by this (4096 = 1) */
#define TP_ENT_FLAGS         0x16u         /* u16: hit bits (below); 0x2000 drawn this frame */
#define TP_ENT_NEXT          0x1Cu         /* u32 -> next in its list */
#define TP_ENT_RADIUS        0x66u         /* u16 */
#define TP_ENT_HEIGHT        0x6Eu         /* u16: its body is a ball of that radius, drawn out this far up */
#define TP_ENT_BRAIN         0x7Cu         /* u32 -> behaviour table; 0 = inactive */
#define TP_ENT_DYING         0x8Cu         /* s8 death countdown (48 at the killing hit) */
#define TP_ENT_METHODS       0xB4u         /* u32 -> method table (enemies only) */
/* Hit bits in TP_ENT_FLAGS. An attack only sets them; the target's own update reacts
 * (for enemies 0x8007FD90 sees (flags & 0x2F0) and calls its hit handler via
 * 0x8008186C, which decides damage, death and knockback - immune enemies ignore the
 * kind they are immune to). Setters: */
#define TP_HIT_TOUCH         0x0010u       /* Jim's body touching it      (0x8007EA04) */
#define TP_HIT_PROJECTILE    0x0020u       /* plasma and other shots      (0x8007E39C) */
#define TP_HIT_SWORD         0x0040u       /* sword swing                 (0x8004E01C, type 0) */
#define TP_HIT_JUMP_ATTACK   0x0080u       /* jump attack                 (type 2) */
#define TP_HIT_STRONG        0x0100u       /* with 0x40: strong swing     (type 1) */
#define TP_SWORD_REACH       342           /* Jim's sword sphere radius (0x8004EB7C) */
#define TP_SWORD_CENTRE_UP   60            /* the sphere sits this far above Jim's position */

/* -------------------------------------------------------------------- races --
 * In the races the player is one model (board/boat, sail and Jim) animated by raw
 * frame records (flags 4/5). Jim is one block of vertices after the anchors.
 * See tools/crash/jim_disc.py and docs/FORMATS.md (TPRD). */
#define TP_RIDER_MIN_RECORDS 8u

/* --------------------------------------------------------------------- HUD --
 * HUD panels live in the level overlay: +0 s16 x, +4 -> descriptor (its +0x0C = the
 * element's draw offset), +0x0C/+0x10/+0x14 callbacks. A live panel's last callback is
 * the HUD's empty routine (jr ra; nop) in the current overlay. */
#define TP_OVL_LO            0x800D8DA4u   /* level overlays load here */
#define TP_OVL_HI            0x800F8000u
#define TP_HUD_DESC_DX       0x0Cu
#define TP_MIPS_JR_RA        0x03E00008u
#define TP_MIPS_NOP          0x00000000u

/* ------------------------------------------------- screen, text and prompts -- */
#define TP_DBG_FONT_X        0x800A9874u   /* s16 debug font start x (stock 20) */
#define TP_CLIP2D            0x800B65B8u   /* s16 x, y, w, h: 2D clip (stock 0,0,512,240) */
#define TP_PROMPT_MARGIN_A   0x800B4FBCu   /* s16 option-page prompt margins (stock 25, 45) */
#define TP_PROMPT_MARGIN_B   0x800B4FC0u
#define TP_INGAME_CLIP       0x800B61D4u   /* s16 x, y, w, h: in-game text clip */
#define TP_MUSIC_VOLUME      0x800B5A98u   /* s32 0 to 127, from the option (0 to 16) by a table */
#define TP_SFX_VOLUME_NOW    0x800B5AF0u   /* s32 0 to 255, likewise */
#define TP_SOUND_STEREO      0x800B5AF4u   /* u8 1 stereo, 0 mono */
#define TP_STREAM_LAYER      0x800C1B44u   /* u32 the track the disc's music goes on with after a menu or speech, 0 = none (0x8002A354) */
#define TP_CAMERA_POS        0x800A97B4u   /* s16 x, y, z; 4.12 direction vectors follow */

/* The loading screen. 0x8005BE9C shows the level's picture (TP_LR_LOADING, when its byte at
 * +0x48 is 2: every slot but the Hub and the credits) and makes 0x8005BBA8 the vblank callback:
 * each frame it flips, draws the bar and adds 1 here, until 0x8005C518 takes the callback away
 * (VSyncCallback(0)) once the level is set up. 0x8005BD5C zeroes it as each level load starts. */
#define TP_LOADSCREEN_FRAMES 0x800B4D98u   /* u32 frames the loading screen has drawn */

/* ------------------------------------------------- title screen (FRONTEND) --
 * Loaded only on the title screen. Menu items are 0x1C-byte records in a pool;
 * menus are 0x24-byte objects holding first | last << 8 | selected << 16 at +0x0C. */
#define TP_FE_POOL           0x800E3970u
#define TP_FE_ITEM(i)        (TP_FE_POOL + (uint32_t)(i) * 0x1Cu)
#define TP_FE_ITEM_SIZE      0x1Cu
#define TP_FE_MENUS          0x800E3DFCu   /* 16 menu objects, 0x24 bytes */
#define TP_FE_MENU_SIZE      0x24u
#define TP_FE_MENU_MAIN      0x800E3DFCu   /* stock items 0..3 */
#define TP_FE_MENU_START     0x800E3E20u   /* stock items 4..6 */
#define TP_FE_NEWGAME_HND    0x800E0D64u   /* item 4's handler: also "FRONTEND is loaded" */
#define TP_FE_NEWGAME_FLAG   0x800E377Fu   /* u8 set to 1 by the New Game handler */
#define TP_FE_LABEL_CLIP     0x800E3D84u   /* s16 x, y, w, h: label clip */
#define TP_FE_ANCHORS        0x800E3CA4u   /* 8 menu anchors, 0x1C bytes (initializer 0x800E0968) */
#define TP_FE_ANCHOR_SIZE    0x1Cu
#define TP_FE_ANCHOR_N       8u
/* FRONTEND.BIN (0xB16C bytes at 0x800D8DA4) ends at 0x800E3F10. Its 7 menus are 0x800E3DFC-0x800E3EF7; its
 * last words are its own variables (0x800E3EF8 memory-card screen mode, 0x800E3F04 card slot, 0x800E3F08
 * Load Game frame counter, 0x800E3F0C save icon angle), so item 51 (0x800E3F04) is FRONTEND's, not free.
 * From the file's end to the heap's fixed start (TP_HEAP_BASE) nothing is used while the title runs: no
 * FRONTEND or EXE code refers there, and a title RAM dump holds only leftover bytes. */
#define TP_FE_BIN_END        0x800E3F10u
#define TP_HEAP_BASE         0x800EFD48u   /* the heap's start, fixed at boot (0x800D96DC -> 0x80072910) */
#define TP_FE_FREE_ARRAYS    0x800E3F90u   /* past items 52-55: relocated anim arrays (56 phases, 56 fades) .. */
#define TP_FE_FREE_LABEL     0x800E4038u   /* .. then our Warp label (24 bytes) .. */
#define TP_FE_QUIT_LABEL     0x800E4050u   /* .. and "Quit to Desktop" (20 bytes), never in a game record */
#define TP_FE_EMPTY_LABEL    0x800E4063u   /* "": its last byte, for a row without a second line of text */
#define TP_FE_FREE_END       0x800E4064u
/* Options items (shared record format; "Screen Setup" becomes our Widescreen toggle) */
#define TP_OPTS_TITLE_ITEM   0x800E3A6Cu   /* FRONTEND item 9, stock handler 0x800DC8E8 */
#define TP_OPTS_TITLE_HND    0x800DC8E8u
#define TP_OPTS_GAME_ITEM    0x800C4F70u   /* in-game item 16, stock handler 0x8006E944 */
#define TP_OPTS_GAME_HND     0x8006E944u

/* ------------------------------------------------------------- pause menu --
 * Built each time the game pauses by 0x8006B530 (docs/RESEARCH.md, "The pause menu"):
 * pages of 0x24 bytes from TP_PM_PAGE0, items in a pool of 20 records of the shared
 * 0x1C-byte format (word 0 = flags << 16 | index; +0x08 handler, +0x0C label, +0x14
 * value, +0x18 the page a submenu item opens). The engine (0x8006BD40, every frame for
 * the open page, through its +0x18) finds the selected item as TP_PM_POOL + sel * 0x1C,
 * so every page's items live in this pool. Entering a submenu pushes the page on a
 * stack of four (0x8006AFC8); a back item pops it (0x8006B028). */
#define TP_HOOK_MENU         0x8006BD40u   /* the menu engine: entry hook (game.toml) */
#define TP_PM_POOL           0x800C4DB0u   /* 20 item records */
#define TP_PM_ITEM(i)        (TP_PM_POOL + (uint32_t)(i) * 0x1Cu)
#define TP_PM_ITEM_SIZE      0x1Cu
#define TP_PM_POOL_ITEMS     20u
#define TP_PM_PAGE0          0x800C4FE0u   /* the pause page: items 0-7 (7 leaves the level); 8 is never used */
#define TP_PM_PAGE_OPTIONS   0x800C5028u   /* Options: items 13-17 (13 is its back item) */
#define TP_PM_PAGE_SIZE      0x24u
#define TP_PM_STACK_DEPTH    0x800B4F20u   /* s16 pages pushed (gp+0xF48); the stack is at 0x800C4D9C */
#define TP_PM_EXIT_ITEM      7u            /* "leave the level", handler 0x8006D8F4 */
#define TP_PM_EXIT_HND       0x8006D8F4u
#define TP_PM_BACK_ITEM      13u
#define TP_PM_FREE_ITEM      8u
/* page fields */
#define TP_PG_TITLE          0x04u         /* -> label */
#define TP_PG_FIRST          0x0Cu         /* u8 first item, then u8 last (+0x0D), u8 selected (+0x0E) */
#define TP_PG_LAST           0x0Du
#define TP_PG_SEL            0x0Eu
#define TP_PG_FLAGS          0x10u         /* u16: | 3 and & ~0x200 closes the menu */
#define TP_PG_POOL           0x20u
/* item fields and flags */
#define TP_MI_HANDLER        0x08u
#define TP_MI_LABEL          0x0Cu
#define TP_MI_PAGE           0x18u
#define TP_MI_BACK           0x0002u
#define TP_MI_SUBMENU        0x0004u
/* Leaving the level from the pause menu, as its item 7 does: close the page (flags),
 * restore the state from before the pause (0x8005955C(*TP_PREPAUSE_STATE, TP_UNPAUSE_CB,
 * 0)), then request the exit (0x8001D418). Exit type 4 goes to the slot in TP_LEVEL_NEXT
 * and changes nothing else (the exit handler 0x8001D0DC; the Credits code uses it too). */
#define TP_PREPAUSE_STATE    0x800B6190u
#define TP_UNPAUSE_CB        0x8006B0B8u
#define TP_EXIT_GOTO_LEVEL   4u

/* ---------------------------------------------------------------- flycam --
 * The developers' free camera. The pause menu switches it (0x8006C660) with these
 * calls, which our frame hook repeats: enter 0x80038D60 then state 3; exit 0x80038E5C
 * then state 448 (both via 0x8005955C), then 0x8002CE34. */
#define TP_FLY_ACTIVE        0x800B43E4u   /* u32 set when entered through the pause menu */
#define TP_FLY_BLOCK         0x800B4F2Fu   /* u8 nonzero: the game hides FlyCam (minigames) */

/* ---------------------------------------------------------------- the frame hook --
 * 0x8001D048, the game's per-frame debug-text routine, is compiled with a
 * function-entry hook (game.toml mod_function_entry_funcs). Code that must run inside
 * the game's frame - calling game routines, writing VRAM - runs from there. */
#define TP_HOOK_FRAME        0x8001D048u
/* main_loop: frame_logic, frame_end, camera_step, draw_step. A picture is drawn from draw_step's entry to the next
 * frame_logic's: after TP_HOOK_FRAME draw_step still calls the level's own drawing (0x800B5A04: menus, race things). */
#define TP_HOOK_DRAW         0x8001BE50u   /* draw_step */
#define TP_HOOK_LOGIC        0x8001B6D0u   /* frame_logic */

/* ---------------------------------------------------------------- the loaded world --
 * The level's world record (docs/FORMATS.md, "The world record") once it is in memory, and where a level with a
 * scenery file of its own steps in (tp_scene.c): the drawing of the world, and the four routines that read the
 * collision grid's lists. Their arguments: a0-a3, then the stack from sp + 0x10. */
#define TP_WORLD_VERTICES    0x800C0660u   /* u32 -> s16 x, y, z, 0 */
#define TP_WORLD_FACES       0x800C0664u   /* u32 -> solid faces of 16 bytes: u16 vertices, normal; s16 the faces across
                                            * the edges 0-1, 1-2, 2-0 (-1 none); u16 surface (0xFFFF plain ground) */
#define TP_WORLD_NORMALS     0x800C0668u   /* u32 -> s16 x, y, z (4096 = 1), 0 */
#define TP_WORLD_CELL_LISTS  0x800C0688u   /* u32 -> u16 faces, each grid cell's list ended by 0xFFFF */
#define TP_WORLD_N_REGIONS   0x800C06A2u   /* u16 counts: the scenery's objects; 0 and world_draw draws nothing */
#define TP_WORLD_N_VERTICES  0x800C06A4u
#define TP_WORLD_N_FACES     0x800C06A6u
#define TP_WORLD_N_NORMALS   0x800C06A8u
#define TP_WORLD_HIDDEN      0x800B59F4u   /* u32 nonzero: world_draw draws nothing */
#define TP_VIEW_FAR          0x80010004u   /* u32 how far scenery is drawn (LEVEL.PAR) */
#define TP_SKY_ON            0x800B5854u   /* u32 the level's sky is drawn (0x80093740) */
#define TP_FACES_SEEN        0x800AFBB8u   /* a bit a solid face: tested in this pass (cleared by 0x8008F5B0) */
#define TP_SWEEP_RADIUS      0x1F800008u   /* s32 the moving sphere's radius (level_move_collide 0x80091774) */
#define TP_VIEW_MATRIX       0x1F8003E0u   /* s16 m[3][3] 4.12, s32 t[3]: the frame's camera */
#define TP_VIEW_POS          0x800B5B4Cu   /* s16 x, y, z: its place */
#define TP_BUCKETS           0x800B6754u   /* the depth buckets, u32 first and last packet: a depth of 8 each, linked from the
                                            * last down (0x8001A11C), 0x20 more before these for what is in front of all */
#define TP_BUCKET_LAST       0x101Fu       /* the last one emptied each frame (0x80085684) */
#define TP_HOOK_WORLD        0x8001AEC4u   /* world_draw */
#define TP_HOOK_SWEEP_CELL   0x80090DA4u   /* a sphere's move: from, to, s16 cell[3], ... */
#define TP_HOOK_RAY_CELL     0x80091ECCu   /* straight up or down: from, how far, s16 cell[3], ..., sp + 0x14 radius */
#define TP_HOOK_PROBE_CELL   0x800327B0u   /* the camera's sphere: s16 cell[3], ..., a3 its place, sp + 0x10 radius */
#define TP_HOOK_TOUCH_CELL   0x800308B4u   /* another of its spheres: place, ..., a2 radius; sp + 0x10 the cell's list */

/* ---- The game's own messages (docs/RESEARCH.md, "Game messages") -----------------
 * The retail game still prints: its loading steps, debug notes and error reports go
 * through two BIOS trampolines, and Sony's libraries print through BIOS printf. The
 * console hooks all four at entry (game.toml mod_function_entry_funcs), so it sees every
 * message whatever the BIOS does with it. */
#define TP_HOOK_PUTS         0x8009D69Cu   /* BIOS B0:3F puts(a0): the game's messages */
#define TP_HOOK_PRINTF       0x8009D6B4u   /* BIOS A0:3F printf(a0, a1..): mostly Sony's libraries */
#define TP_FNTPRINT          0x8009D2CCu   /* FntPrint(stream or text, ...): debug-font text on screen,
                                            * every frame for the debug info - not hooked */

/* The crash report: a CPU exception ends in the game's developer report, drawn with the
 * debug font (TP_FNTPRINT); the session ends there. */
#define TP_HOOK_EXCEPTION    0x8003C8BCu   /* the report routine (tp_crash.c) */
#define TP_EXC_FRAME         0x800B44B0u   /* exception frame: register n at +4n, then */
#define TP_EXC_CAUSE         0x8Cu         /*   Cause: bit 31 in a delay slot, bits 2-6 the code */
#define TP_EXC_PC            0x90u         /*   EPC: where it happened */
#define TP_EXC_NAMES         0x800A9884u   /* char* per exception code: the report's names */
#define TP_GP_GOT_TO_FILE    0x1DF8u       /* gp+: char*, the source file the game last marked */
#define TP_GP_GOT_TO_LINE    0x1DFCu       /* gp+: its line ("Got to: <file> line <n>") */

/* The render-overflow report: a frame needed more drawing space ("renderspace") than the
 * game has - "RENDERSPACE OVERFLOW. TRYING TO DRAW TOO MANY POLYGONS" - and it stops. */
#define TP_HOOK_RENDER_OVERFLOW 0x8003C180u   /* the report routine (tp_crash.c) */
#define TP_RENDER_LIMIT      0x800B4034u   /* u32 bytes a frame may draw (117760: 2944 GT3) */
#define TP_GP_RENDER_USED    0x1DECu       /* gp+: u32 bytes this frame needed */
#define TP_GP_RENDER_FUNCS   0x1DF4u       /* gp+: u32 entries in TP_RENDER_TABLE */
#define TP_RENDER_TABLE      0x800C3E04u   /* per render function: u32 bytes, char* name */

/* The render space: two buffers the frames alternate between (tp_render.c moves them).
 * TP_GP + TP_GP_RENDER_A / _B point at the two render structs, _CUR at the one being built
 * this frame, _ALLOC is its bump pointer (bytes used = it - the struct's TP_RB_BASE). The
 * game's own writers of the bases and the limit: render setup 0x8001BAF4 (MAXIMIZE
 * RENDERSPACE: B = A + limit), level teardown 0x8001D0DC (A back to TP_RENDER_ORIG_BASE,
 * B = A + TP_RENDER_STOCK) and the buffer swap 0x8001A194 (_CUR = the other struct, _ALLOC =
 * its base). Nothing else reads or writes the bases: all 30 uses are in those and in the
 * per-frame render driver's byte counts (0x8001BCCC, 0x8001BE50). */
#define TP_GP_RENDER_A       0x08u         /* gp+: u32 render struct A (one frame's buffer) */
#define TP_GP_RENDER_B       0x0Cu         /* gp+: u32 render struct B (the other frame's) */
#define TP_GP_RENDER_CUR     0x10u         /* gp+: u32 the struct being built this frame */
#define TP_GP_RENDER_ALLOC   0x14u         /* gp+: u32 its bump pointer */
#define TP_RB_BASE           0x88u         /* render struct+: u32 its buffer's base */
#define TP_RB_BACK           0x19u         /* render struct+: u8 r, g, b behind the picture */
#define TP_RENDER_ORIG_BASE  0x800B59F8u   /* u32 the game's own base for A (teardown restores it) */
#define TP_RENDER_STOCK      117760u       /* the game's own bytes a frame (two buffers of it) */

/* The renderer's near-camera queues (filled by the scenery renderer 0x800627F8, drawn by its
 * split-up pass 0x800634E0): a polygon close to the camera (its corners' depths summing to 6144 or
 * less) is not drawn at once but queued, 12 bytes an entry, a zero word ending the list; one that
 * also crosses the near plane goes to the clip queue, which follows. The near queue holds 256 and
 * nothing checks it: past that it runs on into the clip queue - shards and holes near the camera. */
#define TP_NEAR_QUEUE        0x800BEA54u
#define TP_CLIP_QUEUE        0x800BF654u   /* = TP_NEAR_QUEUE + 256 entries */
#define TP_QUEUE_ENTRY       12u
#define TP_QUEUE_SIZE        256u
/* The queues stay here. The top of RAM (0x801C83D0 up) is the game's own render space whenever its own
 * buffers are in use (the title after a level, every level teardown): queues moved there are overwritten
 * by triangles, and the split pass then links one over the BIOS B0 vector. The GPU DMA aperture would
 * work (the runtime's memory accessors map it), but they don't need it: the Spaceport Race, the fullest
 * measured, fills at most 165 and 65 of 256. */

/* The renderer's big-polygon list (in the scenery renderer 0x800627F8): a polygon too big on screen
 * for the GPU (corners 1024 or more apart across, or 511 down) is listed, 8 bytes an entry (the packet,
 * its depth bucket), and after the batch a split pass (0x80066248) cuts each into smaller triangles.
 * Each batch fills the list from its first entry, the next free one kept in the scratchpad's first word
 * (0x1F800000). The game's own holds 256 and nothing checks it: past that it runs into the split pass's
 * constant tables (TP_SPLIT_TABLES: which corner goes where), and every split polygon after is cut from
 * the wrong points (garbage triangles, the GPU stream out of step, VRAM overwritten) until the game is
 * closed, as the tables are never loaded again. The stock game lists very few (2 in a Spaceport Race
 * round), but drawing past the 4:3 sides lists more, so game.toml's 8 bigpoly-* patches point the
 * renderer at a bigger list in the GPU DMA aperture, tp_render.c's first allocation (TP_BIGPOLY_LIST). It holds as many entries as the
 * render space has packets (40 bytes the smallest), so it can't fill before the frame would.
 * tests/test_render.c checks the patches against these addresses. */
#define TP_BIGPOLY_STOCK     0x80012024u   /* the game's own list, 256 entries, unused with the patches */
#define TP_SPLIT_TABLES      0x80012824u   /* the split pass's constant tables, after the game's list */
#define TP_SPLIT_TABLES_END  0x80012984u
#define TP_BIGPOLY_ENTRY     8u
#define TP_BIGPOLY_SIZE      32768u        /* entries: 1 MB of render space / 40 bytes, up to a power of 2 */
#define TP_BIGPOLY_LIST      0x80800000u   /* the aperture's first allocation (tp_render_activate) */
#define TP_BIGPOLY_GUARD     4096u         /* bytes after the list, kept zero: a run past it shows */
#define TP_BIGPOLY_BYTES     (TP_BIGPOLY_SIZE * TP_BIGPOLY_ENTRY + TP_BIGPOLY_GUARD)
#define TP_HOOK_DEBUG_PRINT  0x8003C600u   /* debug print(a0): "Executing LoadLevel"..., calls puts
                                            * unless the gate below is closed */
#define TP_LOAD_THREAD_ON    0x800B4154u   /* u32: 1 while the load thread runs: prints then only if +4 == 1 */
#define TP_HOOK_ERROR        0x8003BB74u   /* error report(a0 message, a1 severity, a2 source file,
                                            * a3 line): prints it between banners, then shows a
                                            * box "file line N (press start to continue)".
                                            * Severity by the wrappers 0x8003C784 / C7EC / C854. */
#define TP_ERR_ERROR         0u            /*   "HEAP OVERFLOW", "Failed to load ..." */
#define TP_ERR_WARNING       1u            /*   "ZERO LENGTH ZIP LINE - NOT ADDING TO LIST" */
#define TP_ERR_NOTICE        2u            /*   "Level Soak has looped, press start to exit" */
/* Sony's library code in the main program (libgpu ResetGraph..., libcd CdSearchFile...,
 * libmcrd): a message whose caller (ra) is in here is a library message. */
#define TP_LIB_CODE_START    0x80096540u   /* ResetGraph, the first of them */
#define TP_LIB_CODE_END      0x800A9000u

/* ------------------------------------------------------------------ hardware -- */
#define TP_GPU_GP0           0x1F801810u   /* write: GP0 commands; read: GPUREAD */
#define TP_GP0_COPY_TO_VRAM  0xA0000000u
#define TP_GP0_COPY_FROM_VRAM 0xC0000000u

#endif
