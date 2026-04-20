/**
 * @file game_shooter.c
 * @brief Color Shooter game for 180-LED WS2812 strip with 3 buttons, buzzer, and optional LCD
 *
 *  Blocks (R/G/B) fall from the top toward LED 0. The player fires colored
 *  bullets upward with three buttons. Matching colors → eliminate + score;
 *  mismatch → bullet reverses, penalty. LEDs 0-2 show a flame effect.
 *
 * @version 0.1
 * @date 2026-04-16
 * @copyright Copyright (c) Tuya Inc. All Rights Reserved.
 */

/* ── Includes ──────────────────────────────────────────────────────────── */
#include "game_shooter.h"

#include "tal_api.h"
#include "tdl_pixel_dev_manage.h"
#include "tdl_pixel_color_manage.h"
#include "tdl_button_manage.h"
#include "board_buzzer_api.h"
#include "tdl_audio_manage.h"
#include "laser_sfx.h"

#if GAME_USE_DISPLAY
#include "tdl_display_manage.h"
#include <stdio.h>
#endif

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* ── Types ─────────────────────────────────────────────────────────────── */
typedef enum {
    GCOLOR_NONE = 0,
    GCOLOR_RED,
    GCOLOR_GREEN,
    GCOLOR_BLUE,
    GCOLOR_YELLOW,
    GCOLOR_PINK,            /* skill triple-shot color */
} GAME_COLOR_E;

typedef enum {
    GAME_MODE_SINGLE = 0,   /* normal single-player (default) */
    GAME_MODE_BATTLE,       /* 2-player mirror battle         */
} GAME_MODE_E;

typedef struct {
    bool         active;
    int16_t      pos;           /* GAME_FIELD_START .. strip top */
    GAME_COLOR_E color;
    bool         is_shell;      /* true → was a mismatched bullet */
} GAME_BLOCK_T;

typedef struct {
    bool         active;
    int16_t      pos;
    GAME_COLOR_E color;
} GAME_BULLET_T;

typedef struct {
    uint32_t      score;
    uint8_t       lives;
    uint8_t       level;
    uint8_t       combo;
    bool          game_over;
    uint32_t      spawn_interval_ms;
    uint32_t      fall_interval_ms;
    GAME_BLOCK_T  blocks[GAME_MAX_BLOCKS];
    GAME_BULLET_T bullets[GAME_MAX_BULLETS];
} GAME_STATE_T;

/* ── Speed table ───────────────────────────────────────────────────────── */
static const uint32_t SPAWN_TABLE[] = {2000, 1850, 1650, 1400, 1100, 800, 800, 800, 800, 800};
static const uint32_t FALL_TABLE[]  = { 400,  370,  340,  300,  260, 220, 200, 200, 200, 200};
#define SPEED_TABLE_LEN (sizeof(SPAWN_TABLE) / sizeof(SPAWN_TABLE[0]))

/* ── Sound effects ─────────────────────────────────────────────────────── */
static const BUZZER_SEQ_ENTRY_T s_sfx_shoot_ent[] = {
    {NOTE_C5, 30, 25}, {NOTE_E5, 30, 25},
};
static const BUZZER_SEQUENCE_T s_sfx_shoot = {s_sfx_shoot_ent, 2, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_hit_ent[] = {
    {NOTE_E5, 40, 25}, {NOTE_G5, 40, 25}, {NOTE_C6, 60, 25},
};
static const BUZZER_SEQUENCE_T s_sfx_hit = {s_sfx_hit_ent, 3, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_miss_ent[] = {
    {NOTE_E4, 60, 25}, {NOTE_C4, 100, 25},
};
static const BUZZER_SEQUENCE_T s_sfx_miss = {s_sfx_miss_ent, 2, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_die_ent[] = {
    {NOTE_G4, 80, 25}, {NOTE_E4, 80, 25}, {NOTE_C4, 150, 25},
};
static const BUZZER_SEQUENCE_T s_sfx_die = {s_sfx_die_ent, 3, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_over_ent[] = {
    {NOTE_E5, 200, 25}, {0, 80, 0}, {NOTE_D5, 200, 25},
    {0, 80, 0}, {NOTE_C5, 200, 25}, {0, 80, 0}, {NOTE_B4, 400, 25},
};
static const BUZZER_SEQUENCE_T s_sfx_over = {s_sfx_over_ent, 7, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_count_ent[] = {
    {NOTE_A5, 80, 20},
};
static const BUZZER_SEQUENCE_T s_sfx_count = {s_sfx_count_ent, 1, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_go_ent[] = {
    {NOTE_E6, 150, 25},
};
static const BUZZER_SEQUENCE_T s_sfx_go = {s_sfx_go_ent, 1, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_skill_ready_ent[] = {
    {NOTE_G5, 60, 25}, {NOTE_B5, 60, 25}, {NOTE_E6, 120, 25},
};
static const BUZZER_SEQUENCE_T s_sfx_skill_ready = {s_sfx_skill_ready_ent, 3, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_skill_ent[] = {
    {NOTE_E6, 50, 25}, {NOTE_C6, 50, 25}, {NOTE_E6, 50, 25}, {NOTE_C6, 200, 25},
};
static const BUZZER_SEQUENCE_T s_sfx_skill = {s_sfx_skill_ent, 4, false};

static const BUZZER_SEQ_ENTRY_T s_sfx_boom_ent[] = {
    {NOTE_G4, 50, 30}, {NOTE_E4, 80, 30}, {NOTE_C4, 180, 30},
};
static const BUZZER_SEQUENCE_T s_sfx_boom = {s_sfx_boom_ent, 3, false};

/* ── Static variables ──────────────────────────────────────────────────── */
static PIXEL_HANDLE_T  s_pixel       = NULL;
static GAME_STATE_T    s_game;
static PIXEL_COLOR_T   s_strip[GAME_LED_STRIP_MAX];
static uint8_t         s_flash[GAME_LED_STRIP_MAX]; /* flash countdown frames */
static uint16_t        s_led_count     = GAME_LED_DEFAULT; /* active strip length */

static volatile GAME_COLOR_E s_pending_shot = GCOLOR_NONE;
static volatile bool         s_enter_brightness_mode = false;
static volatile bool         s_enter_strip_len_mode  = false;

static uint8_t  s_brightness_level = 3;  /* 1-10, each level = 10%, default 30% */

/* ── Game mode ─────────────────────────────────────────────────────────── */
static GAME_MODE_E   s_game_mode        = GAME_MODE_SINGLE;
static volatile bool s_enter_battle_mode = false;

/* ── Single-player health system ──────────────────────────────────────── */
static int16_t s_health_count    = GAME_HEALTH_INIT; /* HealthCount, 0 = game over  */
static uint8_t s_sp_combo        = 0;               /* ComboCount for HP gain       */
static bool    s_game_won        = false;            /* true when health fills strip  */
static bool    s_skill_charged   = false;            /* true after 4 consecutive kills */
static bool    s_skill_speed_boost = false;          /* 2× fall speed active this game */
static uint8_t s_miss_streak      = 0;               /* consecutive miss count */

/* ── Battle mode entry state machine (interrupt-safe) ─────────────────── */
static volatile uint8_t  s_btl_stage = 0;  /* 0=idle  2=BATTLE_READY (P46 long) */

static TDL_BUTTON_HANDLE s_btn_r = NULL;
static TDL_BUTTON_HANDLE s_btn_g = NULL;
static TDL_BUTTON_HANDLE s_btn_b = NULL;

#if GAME_USE_DISPLAY
static TDL_DISP_HANDLE_T       s_disp    = NULL;
static TDL_DISP_FRAME_BUFF_T  *s_disp_fb = NULL;
static bool                     s_disp_swap = false;
static uint16_t                 s_disp_w = 240;
static uint16_t                 s_disp_h = 240;
#endif

/* ── RNG (xorshift32) ─────────────────────────────────────────────────── */
static uint32_t s_rng = 1;

static uint32_t __rand(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static uint32_t __rand_range(uint32_t lo, uint32_t hi)
{
    if (lo >= hi) return lo;
    return lo + (__rand() % (hi - lo + 1));
}

/** @brief Top playable LED index (inclusive) for current strip length */
static inline int16_t __field_top(void)
{
    return (int16_t)(s_led_count - 1U);
}

/**
 * @brief Clamp strip length to GAME_LED_MIN..GAME_LED_MAX on GAME_LED_STEP grid
 * @param[in,out] n length in LEDs
 * @return none
 */
static void __normalize_strip_len(uint16_t *n)
{
    if (*n < GAME_LED_MIN) {
        *n = GAME_LED_MIN;
    }
    if (*n > GAME_LED_MAX) {
        *n = GAME_LED_MAX;
    }
    *n = (uint16_t)(GAME_LED_MIN +
                    ((*n - GAME_LED_MIN) / GAME_LED_STEP) * GAME_LED_STEP);
}

/**
 * @brief Deactivate blocks/bullets beyond current strip after length shrink
 * @return none
 */
static void __clamp_entities_to_strip(void)
{
    int16_t top = __field_top();

    for (int i = 0; i < GAME_MAX_BLOCKS; i++) {
        if (s_game.blocks[i].active && s_game.blocks[i].pos > top) {
            s_game.blocks[i].active = false;
        }
    }
    for (int i = 0; i < GAME_MAX_BULLETS; i++) {
        if (s_game.bullets[i].active && s_game.bullets[i].pos > top) {
            s_game.bullets[i].active = false;
        }
    }
}

/* ── Pixel color helpers ───────────────────────────────────────────────── */
/**
 * @brief Set PIXEL_COLOR_T with explicit brightness percentage.
 *        Board uses RGB_ORDER with WS2812 (GRB wire): swap R↔G fields.
 */
static inline void __set_rgb_bri(PIXEL_COLOR_T *p, uint8_t r, uint8_t g, uint8_t b, uint8_t bri_pct)
{
    p->red   = (uint16_t)((uint32_t)g * bri_pct * GAME_COLOR_RES / 255 / 100);
    p->green = (uint16_t)((uint32_t)r * bri_pct * GAME_COLOR_RES / 255 / 100);
    p->blue  = (uint16_t)((uint32_t)b * bri_pct * GAME_COLOR_RES / 255 / 100);
    p->cold  = 0;
    p->warm  = 0;
}

/** @brief Set PIXEL_COLOR_T using current global brightness */
static inline void __set_rgb(PIXEL_COLOR_T *p, uint8_t r, uint8_t g, uint8_t b)
{
    __set_rgb_bri(p, r, g, b, (uint8_t)(s_brightness_level * 10));
}

static void __color_to_rgb(GAME_COLOR_E c, uint8_t *r, uint8_t *g, uint8_t *b)
{
    switch (c) {
    case GCOLOR_RED:    *r = 255; *g = 0;   *b = 0;   break;
    case GCOLOR_GREEN:  *r = 0;   *g = 255; *b = 0;   break;
    case GCOLOR_BLUE:   *r = 0;   *g = 0;   *b = 255; break;
    case GCOLOR_YELLOW: *r = 255; *g = 180; *b = 0;   break;
    case GCOLOR_PINK:   *r = 255; *g = 20;  *b = 200; break;
    default:            *r = 0;   *g = 0;   *b = 0;   break;
    }
}

/* ── Sound helper ──────────────────────────────────────────────────────── */
static void __play_sfx(const BUZZER_SEQUENCE_T *seq)
{
    board_buzzer_play_sequence_async(seq);
}

/* ── Audio (laser SFX via speaker) ────────────────────────────────────── */
static TDL_AUDIO_HANDLE_T  s_audio_hdl   = NULL;
static THREAD_HANDLE        s_audio_thrd  = NULL;
static volatile bool        s_laser_pending = false;

static void __audio_play_thread(void *arg)
{
    (void)arg;

#if defined(AUDIO_CODEC_NAME)
    if (tdl_audio_find(AUDIO_CODEC_NAME, &s_audio_hdl) != OPRT_OK || s_audio_hdl == NULL) {
        PR_ERR("GAME: audio device '%s' not found", AUDIO_CODEC_NAME);
        return;
    }
    if (tdl_audio_open(s_audio_hdl, NULL) != OPRT_OK) {
        PR_ERR("GAME: audio open failed");
        s_audio_hdl = NULL;
        return;
    }
    tdl_audio_volume_set(s_audio_hdl, 80);
    PR_NOTICE("GAME: audio ready (%s)", AUDIO_CODEC_NAME);
#else
    PR_NOTICE("GAME: AUDIO_CODEC_NAME not defined, laser SFX disabled");
    return;
#endif

    while (1) {
        if (s_laser_pending) {
            s_laser_pending = false;
            tdl_audio_play_stop(s_audio_hdl);
            tdl_audio_play(s_audio_hdl, (uint8_t *)laser_pcm_data, LASER_PCM_SIZE);
        }
        tal_system_sleep(10);
    }
}

static void __audio_init(void)
{
    THREAD_CFG_T cfg = {0};
    cfg.stackDepth = 1024 * 4;
    cfg.priority   = THREAD_PRIO_3;
    cfg.thrdname   = "game_audio";
    tal_thread_create_and_start(&s_audio_thrd, NULL, NULL, __audio_play_thread, NULL, &cfg);
}

static void __play_laser(void)
{
    s_laser_pending = true;
}

/* ── HSV → RGB (h 0-359, s/v 0-255) ──────────────────────────────────── */
static void __hsv_to_rgb(uint16_t h, uint8_t s, uint8_t v, uint8_t *r, uint8_t *g, uint8_t *b)
{
    if (s == 0) { *r = *g = *b = v; return; }
    uint8_t region = (uint8_t)(h / 60);
    uint16_t rem   = (uint16_t)((h % 60) * 255 / 60);
    uint8_t p = (uint8_t)((uint16_t)v * (255 - s) / 255);
    uint8_t q = (uint8_t)((uint16_t)v * (255 - (uint16_t)s * rem / 255) / 255);
    uint8_t t = (uint8_t)((uint16_t)v * (255 - (uint16_t)s * (255 - rem) / 255) / 255);
    switch (region) {
    case 0:  *r = v; *g = t; *b = p; break;
    case 1:  *r = q; *g = v; *b = p; break;
    case 2:  *r = p; *g = v; *b = t; break;
    case 3:  *r = p; *g = q; *b = v; break;
    case 4:  *r = t; *g = p; *b = v; break;
    default: *r = v; *g = p; *b = q; break;
    }
}

/* ── Check if any bullet is in flight ─────────────────────────────────── */
static bool __has_active_bullet(void)
{
    for (int i = 0; i < GAME_MAX_BULLETS; i++) {
        if (s_game.bullets[i].active) return true;
    }
    return false;
}

/* ── Block management ──────────────────────────────────────────────────── */
static GAME_BLOCK_T *__find_free_block(void)
{
    for (int i = 0; i < GAME_MAX_BLOCKS; i++) {
        if (!s_game.blocks[i].active) return &s_game.blocks[i];
    }
    return NULL;
}

static void __spawn_block(void)
{
    GAME_BLOCK_T *b = __find_free_block();
    if (b == NULL) return;

    /* Avoid overlap at spawn point */
    for (int i = 0; i < GAME_MAX_BLOCKS; i++) {
        if (s_game.blocks[i].active && s_game.blocks[i].pos == __field_top()) {
            return;
        }
    }

    b->active   = true;
    b->pos      = __field_top();
    b->color    = (GAME_COLOR_E)__rand_range(GCOLOR_RED, GCOLOR_BLUE);
    b->is_shell = false;
}

static void __fall_blocks(void)
{
    for (int i = 0; i < GAME_MAX_BLOCKS; i++) {
        if (!s_game.blocks[i].active) continue;
        s_game.blocks[i].pos--;

        if (s_game.blocks[i].pos < (int16_t)GAME_FLAME_ZONE) {
            /* Block reached fire zone → drain health */
            s_game.blocks[i].active = false;
            s_sp_combo = 0;
            if (s_health_count > 0) s_health_count--;
            __play_sfx(&s_sfx_die);
            PR_NOTICE("GAME: health-- = %d", s_health_count);
            if (s_health_count <= 0) {
                s_game.game_over = true;
            }
        }
    }
}

/* ── Bullet management ─────────────────────────────────────────────────── */
static GAME_BULLET_T *__find_free_bullet(void)
{
    for (int i = 0; i < GAME_MAX_BULLETS; i++) {
        if (!s_game.bullets[i].active) return &s_game.bullets[i];
    }
    return NULL;
}

static void __create_bullet(GAME_COLOR_E color)
{
    GAME_BULLET_T *b = __find_free_bullet();
    if (b == NULL) return;

    b->active   = true;
    b->pos      = GAME_FIELD_START;
    b->color    = color;
    __play_laser();
    __play_sfx(&s_sfx_shoot);
}

static void __move_bullets(void)
{
    for (int i = 0; i < GAME_MAX_BULLETS; i++) {
        GAME_BULLET_T *b = &s_game.bullets[i];
        if (!b->active) continue;

        b->pos++;   /* always upward */
        if (b->pos > __field_top()) {
            b->active = false;
        }
    }
}

/* ── Shell creation (mismatch bullet → falling block) ─────────────────── */
static void __create_shell(int16_t pos, GAME_COLOR_E color)
{
    GAME_BLOCK_T *b = __find_free_block();
    if (b == NULL) return;
    b->active   = true;
    b->pos      = pos;
    b->color    = color;
    b->is_shell = true;
}

/* ── Explosion ripple: rainbow wave expanding from collision point ─────── */
static void __strip_black(void); /* defined later, used in explosion ripple */
static void __explosion_ripple(int16_t center_pos)
{
    PR_NOTICE("GAME: BOOM! ripple at %d", center_pos);
    __play_sfx(&s_sfx_boom);

    uint8_t  bri     = (uint8_t)(s_brightness_level * 10);
    if (bri < 20) bri = 20;
    int16_t  max_r   = (int16_t)(s_led_count / 2 + 8);
    int16_t  total   = (int16_t)(max_r + 8); /* extra frames for tail to clear */

    for (int16_t frame = 0; frame < total; frame++) {
        PIXEL_COLOR_T black = {0};
        for (int i = 0; i < (int)s_led_count; i++) s_strip[i] = black;

        /* 8-LED fading tail behind the expanding ring */
        for (int t = 0; t < 8; t++) {
            int16_t radius = (int16_t)(frame - t);
            if (radius < 0) continue;

            /* Hue cycles through rainbow as ring expands */
            uint16_t hue = (uint16_t)((uint32_t)radius * 360U / (uint32_t)(max_r > 0 ? max_r : 1));
            uint8_t  rv, gv, bv;
            __hsv_to_rgb(hue, 255, 255, &rv, &gv, &bv);

            /* Quadratic brightness fade: head brightest, tip dark */
            uint8_t v = (uint8_t)((uint32_t)bri * (uint32_t)(8 - t) * (8 - t) / 64);
            if (v < 1 && t < 7) v = 1;

            int16_t lpos = (int16_t)(center_pos - radius);
            int16_t rpos = (int16_t)(center_pos + radius);
            if (lpos >= 0 && lpos < (int16_t)s_led_count)
                __set_rgb_bri(&s_strip[lpos], rv, gv, bv, v);
            if (rpos != lpos && rpos >= 0 && rpos < (int16_t)s_led_count)
                __set_rgb_bri(&s_strip[rpos], rv, gv, bv, v);
        }

        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(8);
    }

    __strip_black();
    tal_system_sleep(30);
}

/* ── Skill: triple pink shot + 2× fall speed ──────────────────────────── */
static void __fire_skill(void)
{
    PR_NOTICE("GAME: SKILL! triple pink shot + 2x speed boost");
    __play_sfx(&s_sfx_skill);

    /* Flash and instantly clear all active blocks */
    for (int i = 0; i < GAME_MAX_BLOCKS; i++) {
        if (s_game.blocks[i].active) {
            s_flash[s_game.blocks[i].pos] = 8;
            s_game.blocks[i].active = false;
        }
    }

    /* Fire 3 pink bullets from the flame zone bottom */
    int spawned = 0;
    for (int i = 0; i < GAME_MAX_BULLETS && spawned < 3; i++) {
        if (!s_game.bullets[i].active) {
            s_game.bullets[i].active = true;
            s_game.bullets[i].pos    = (int16_t)(GAME_FIELD_START + spawned);
            s_game.bullets[i].color  = GCOLOR_PINK;
            spawned++;
        }
    }

    /* 2× fall speed (only once per game, cap at 100ms) */
    if (!s_skill_speed_boost) {
        s_skill_speed_boost = true;
        if (s_game.fall_interval_ms > 100) {
            s_game.fall_interval_ms /= 2;
            if (s_game.fall_interval_ms < 100) s_game.fall_interval_ms = 100;
        }
        if (s_game.spawn_interval_ms > 400) {
            s_game.spawn_interval_ms /= 2;
            if (s_game.spawn_interval_ms < 400) s_game.spawn_interval_ms = 400;
        }
        PR_NOTICE("GAME: speed boost active → fall=%ums spawn=%ums",
                  s_game.fall_interval_ms, s_game.spawn_interval_ms);
    }
}

/* ── Collision detection ───────────────────────────────────────────────── */
static void __check_collisions(void)
{
    for (int bi = 0; bi < GAME_MAX_BULLETS; bi++) {
        GAME_BULLET_T *bul = &s_game.bullets[bi];
        if (!bul->active) continue;

        for (int bk = 0; bk < GAME_MAX_BLOCKS; bk++) {
            GAME_BLOCK_T *blk = &s_game.blocks[bk];
            if (!blk->active) continue;
            if (blk->pos != bul->pos) continue;

            /* Collision detected */
            if (bul->color == blk->color || bul->color == GCOLOR_PINK) {
                bool is_pink = (bul->color == GCOLOR_PINK);
                /* Match (or pink skill-shot) → eliminate both, +score */
                blk->active = false;
                bul->active = false;
                s_flash[bul->pos] = 6;
                __play_sfx(&s_sfx_hit);

                if (is_pink) {
                    /* Pink triple-shot: 2× score, no combo/health tracking */
                    s_game.score += (uint32_t)GAME_SCORE_PER_HIT * 2u;
                    PR_NOTICE("GAME: PINK HIT! score=%u", s_game.score);
                } else {
                    s_game.combo++;
                    s_game.score += (uint32_t)GAME_SCORE_PER_HIT * s_game.combo;
                    PR_NOTICE("GAME: HIT! score=%u combo=%u", s_game.score, s_game.combo);
                    s_miss_streak = 0; /* reset miss streak on success */
                    /* Skill: charge at combo=4, fire at combo=5 */
                    if (s_game.combo == 4) {
                        s_skill_charged = true;
                        __play_sfx(&s_sfx_skill_ready);
                        PR_NOTICE("GAME: SKILL CHARGED! (combo=4)");
                    } else if (s_skill_charged && s_game.combo >= 5) {
                        __fire_skill();
                        s_skill_charged = false;
                        s_game.combo = 0;
                    }
                    /* Health: 3 consecutive hits → +1 HP */
                    s_sp_combo++;
                    if (s_sp_combo >= GAME_HEALTH_COMBO) {
                        s_sp_combo = 0;
                        if (s_health_count < (int16_t)s_led_count) {
                            s_health_count++;
                            PR_NOTICE("GAME: health++ = %d", s_health_count);
                            if (s_health_count >= (int16_t)s_led_count) {
                                s_game_won   = true;
                                s_game.game_over = true;
                            }
                        }
                    }
                }
            } else {
                /* Mismatch → remove target block; bullet becomes shell at same cell */
                int16_t shell_pos = bul->pos;
                GAME_COLOR_E shell_clr = bul->color;
                bul->active = false;
                blk->active = false;
                __create_shell(shell_pos, shell_clr);
                s_flash[shell_pos] = 3;
                if (s_game.score >= GAME_SCORE_PENALTY) {
                    s_game.score -= GAME_SCORE_PENALTY;
                } else {
                    s_game.score = 0;
                }
                s_game.combo = 0;
                s_sp_combo   = 0;
                s_skill_charged = false;
                /* Track consecutive misses → explosion on 2nd */
                s_miss_streak++;
                if (s_miss_streak >= 2) {
                    s_miss_streak = 0;
                    __explosion_ripple(shell_pos);
                }
                /* Mismatch costs health */
                if (s_health_count > 0) s_health_count--;
                if (s_health_count <= 0) s_game.game_over = true;
                __play_sfx(&s_sfx_miss);
                PR_NOTICE("GAME: MISS → shell at %d, health=%d", shell_pos, s_health_count);
            }
            break; /* one collision per bullet per tick */
        }
    }
}

/* ── LED strip rendering ───────────────────────────────────────────────── */
static void __render_flame(bool shooting)
{
    /* idle ≈ 1/6 of game brightness (5% when level=3); shooting = full */
    uint8_t flame_bri = shooting ? (uint8_t)(s_brightness_level * 10)
                                 : (uint8_t)(s_brightness_level * 10 / 6);
    if (flame_bri < 1) flame_bri = 1;

    for (int i = 0; i < GAME_FLAME_ZONE; i++) {
        uint8_t r, g, b;
        uint32_t dice = __rand_range(0, 5);
        if (dice < 3) {
            /* Orange */
            r = (uint8_t)__rand_range(200, 255);
            g = (uint8_t)__rand_range(40, 100);
            b = 0;
        } else if (dice < 5) {
            /* Red */
            r = (uint8_t)__rand_range(180, 255);
            g = (uint8_t)__rand_range(0, 20);
            b = 0;
        } else {
            /* Yellow flash */
            r = 255;
            g = (uint8_t)__rand_range(180, 230);
            b = 0;
        }
        __set_rgb_bri(&s_strip[i], r, g, b, flame_bri);
    }
}

/* ── Health bar renderer (single-player) ─────────────────────────────── */
/**
 * @brief Paint bottom s_health_count LEDs green with breathing effect.
 *        Called before game objects so they render on top.
 */
static void __render_health_bar(void)
{
    uint32_t now   = tal_system_get_millisecond();
    uint32_t phase = (now / 8) % 256;
    uint8_t  wave  = (phase < 128) ? (uint8_t)(phase * 2) : (uint8_t)((255 - phase) * 2);
    uint8_t  base_bri = (uint8_t)(s_brightness_level * 10);
    uint8_t  bri = (uint8_t)((uint32_t)base_bri * (20 + (uint32_t)wave * 80 / 255) / 100);
    if (bri < 1) bri = 1;

    int16_t hc = s_health_count;
    if (hc > (int16_t)s_led_count) hc = (int16_t)s_led_count;
    if (hc < 0) hc = 0;

    for (int i = 0; i < (int)hc; i++) {
        __set_rgb_bri(&s_strip[i], 0, 255, 0, bri);
    }
}

static void __render_strip(void)
{
    /* ① Clear full strip */
    PIXEL_COLOR_T black = {0};
    for (int i = 0; i < (int)s_led_count; i++) {
        s_strip[i] = black;
    }

    /* ② Health bar (single-player) — painted before game objects */
    if (s_game_mode == GAME_MODE_SINGLE) {
        __render_health_bar();
        /* Skill charged: pulse first 3 LEDs pink as ready indicator */
        if (s_skill_charged) {
            uint32_t now2 = tal_system_get_millisecond();
            uint32_t ph2  = (now2 / 4) % 256;
            uint8_t  wave2 = (ph2 < 128) ? (uint8_t)(ph2 * 2) : (uint8_t)((255 - ph2) * 2);
            uint8_t  sbri = (uint8_t)(40 + (uint32_t)wave2 * 160 / 255);
            for (int si = 0; si < 3 && si < (int)s_led_count; si++) {
                __set_rgb_bri(&s_strip[si], 255, 20, 200, sbri);
            }
        }
    }

    /* ③ Draw blocks (shells pulse) */
    for (int i = 0; i < GAME_MAX_BLOCKS; i++) {
        GAME_BLOCK_T *blk = &s_game.blocks[i];
        if (!blk->active || blk->pos < GAME_FIELD_START || blk->pos > __field_top()) {
            continue;
        }
        uint8_t r, g, b;
        __color_to_rgb(blk->color, &r, &g, &b);
        if (blk->is_shell) {
            /* Shell blocks pulse to distinguish from normal blocks */
            uint8_t pulse = (uint8_t)((tal_system_get_millisecond() / 50) % 2 ? 160 : 80);
            r = (uint8_t)(r * pulse / 255);
            g = (uint8_t)(g * pulse / 255);
            b = (uint8_t)(b * pulse / 255);
        }
        __set_rgb(&s_strip[blk->pos], r, g, b);
    }

    /* ④ Draw bullets (pure color, upward only) */
    for (int i = 0; i < GAME_MAX_BULLETS; i++) {
        GAME_BULLET_T *bul = &s_game.bullets[i];
        if (!bul->active || bul->pos < GAME_FIELD_START || bul->pos > __field_top()) {
            continue;
        }
        uint8_t r, g, b;
        __color_to_rgb(bul->color, &r, &g, &b);
        __set_rgb(&s_strip[bul->pos], r, g, b);
    }

    /* ⑤ Flash overlay (white) */
    for (int i = 0; i < (int)s_led_count; i++) {
        if (s_flash[i] > 0) {
            __set_rgb(&s_strip[i], 255, 255, 255);
            s_flash[i]--;
        }
    }

    /* ⑥ Flame only in non-single-player modes (battle uses own render) */
    if (s_game_mode != GAME_MODE_SINGLE) {
        bool shooting = __has_active_bullet();
        __render_flame(shooting);
    }

    /* Push to hardware */
    if (s_pixel) {
        tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
        tdl_pixel_dev_refresh(s_pixel);
    }
}

static void __strip_black(void)
{
    PIXEL_COLOR_T black = {0};
    for (int i = 0; i < (int)s_led_count; i++) {
        s_strip[i] = black;
    }
    if (s_pixel) {
        tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
        tdl_pixel_dev_refresh(s_pixel);
    }
}

static void __strip_solid(uint8_t r, uint8_t g, uint8_t b)
{
    for (int i = 0; i < (int)s_led_count; i++) {
        __set_rgb(&s_strip[i], r, g, b);
    }
    if (s_pixel) {
        tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
        tdl_pixel_dev_refresh(s_pixel);
    }
}

/* ── Display HUD (optional) ────────────────────────────────────────────── */
#if GAME_USE_DISPLAY

/* ── Font data (5×7 bitmap: 0-9, A-Z, space) ──────────────────────────── */
#define FONT_W  5
#define FONT_H  7

static const uint8_t s_font[][FONT_H] = {
    /* 0 */ {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},
    /* 1 */ {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    /* 2 */ {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},
    /* 3 */ {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
    /* 4 */ {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},
    /* 5 */ {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    /* 6 */ {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},
    /* 7 */ {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    /* 8 */ {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
    /* 9 */ {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    /* A */ {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},
    /* B */ {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
    /* C */ {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
    /* D */ {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},
    /* E */ {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},
    /* F */ {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
    /* G */ {0x0E,0x11,0x10,0x17,0x11,0x11,0x0E},
    /* H */ {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
    /* I */ {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
    /* J */ {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
    /* K */ {0x11,0x12,0x14,0x18,0x14,0x12,0x11},
    /* L */ {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
    /* M */ {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},
    /* N */ {0x11,0x11,0x19,0x15,0x13,0x11,0x11},
    /* O */ {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
    /* P */ {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
    /* Q */ {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},
    /* R */ {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
    /* S */ {0x0E,0x11,0x10,0x0E,0x01,0x11,0x0E},
    /* T */ {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
    /* U */ {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
    /* V */ {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
    /* W */ {0x11,0x11,0x11,0x15,0x15,0x15,0x0A},
    /* X */ {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
    /* Y */ {0x11,0x11,0x0A,0x04,0x04,0x04,0x04},
    /* Z */ {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
    /*SP */ {0x00,0x00,0x00,0x00,0x00,0x00,0x00},
};
#define FONT_IDX_SPACE 36

static int __font_index(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'Z') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 10;
    return FONT_IDX_SPACE;
}

#define RGB565(r, g, b)  ((uint16_t)(((r)&0xF8)<<8) | (((g)&0xFC)<<3) | ((b)>>3))
#define COL_BLACK     0x0000
#define COL_WHITE     0xFFFF
#define COL_RED       0xF800
#define COL_GREEN     0x07E0
#define COL_BLUE      0x001F
#define COL_YELLOW    0xFFE0
#define COL_ORANGE    RGB565(255, 165, 0)
#define COL_DARK_GRAY RGB565(40, 40, 40)

static void __draw_char(uint16_t x, uint16_t y, char ch, uint32_t color, uint8_t scale)
{
    if (s_disp_fb == NULL) return;
    int idx = __font_index(ch);
    for (int row = 0; row < FONT_H; row++) {
        uint8_t bits = s_font[idx][row];
        for (int col = 0; col < FONT_W; col++) {
            if (bits & (0x10 >> col)) {
                TDL_DISP_RECT_T r = {
                    (uint16_t)(x + col * scale),
                    (uint16_t)(y + row * scale),
                    (uint16_t)(x + col * scale + scale - 1),
                    (uint16_t)(y + row * scale + scale - 1),
                };
                tdl_disp_draw_fill(s_disp_fb, &r, color, s_disp_swap);
            }
        }
    }
}

static void __draw_text(uint16_t x, uint16_t y, const char *str, uint32_t color, uint8_t scale)
{
    uint16_t cx = x;
    while (*str) {
        __draw_char(cx, y, *str, color, scale);
        cx += (FONT_W + 1) * scale;
        str++;
    }
}

static void __display_hud(void)
{
    if (s_disp == NULL || s_disp_fb == NULL) return;

    tdl_disp_draw_fill_full(s_disp_fb, COL_BLACK, s_disp_swap);

    /* Lives (y=8) */
    __draw_text(8, 8, "LIVES", COL_WHITE, 2);
    for (int i = 0; i < GAME_MAX_LIVES; i++) {
        uint32_t c = ((uint32_t)i < s_game.lives) ? COL_RED : COL_DARK_GRAY;
        TDL_DISP_RECT_T r = {
            (uint16_t)(90 + i * 32), 8,
            (uint16_t)(90 + i * 32 + 24), 24,
        };
        tdl_disp_draw_fill(s_disp_fb, &r, c, s_disp_swap);
    }

    /* Score (y=50) */
    __draw_text(8, 50, "SCORE", COL_WHITE, 2);
    char buf[12];
    snprintf(buf, sizeof(buf), "%05u", (unsigned)s_game.score);
    __draw_text(8, 74, buf, COL_YELLOW, 4);

    /* Level (y=120) */
    __draw_text(8, 125, "LEVEL", COL_WHITE, 2);
    snprintf(buf, sizeof(buf), "%u", (unsigned)s_game.level);
    __draw_text(90, 120, buf, COL_GREEN, 3);

    /* Combo (y=170) */
    __draw_text(8, 170, "COMBO", COL_WHITE, 2);
    snprintf(buf, sizeof(buf), "X%u", (unsigned)s_game.combo);
    __draw_text(90, 168, buf, COL_ORANGE, 3);

    s_disp_fb->x_start = 0;
    s_disp_fb->y_start = 0;
    s_disp_fb->width   = s_disp_w;
    s_disp_fb->height  = s_disp_h;
    tdl_disp_dev_flush(s_disp, s_disp_fb);
}

static void __display_game_over(void)
{
    if (s_disp == NULL || s_disp_fb == NULL) return;

    tdl_disp_draw_fill_full(s_disp_fb, RGB565(40, 0, 0), s_disp_swap);

    uint16_t cx;
    /* GAME */
    cx = (s_disp_w - 4 * (FONT_W + 1) * 4) / 2;
    __draw_text(cx, 30, "GAME", COL_RED, 4);
    /* OVER */
    cx = (s_disp_w - 4 * (FONT_W + 1) * 4) / 2;
    __draw_text(cx, 68, "OVER", COL_RED, 4);

    /* Final score */
    __draw_text(8, 130, "SCORE", COL_WHITE, 2);
    char buf[12];
    snprintf(buf, sizeof(buf), "%05u", (unsigned)s_game.score);
    __draw_text(8, 154, buf, COL_YELLOW, 4);

    /* Prompt */
    cx = (s_disp_w - 15 * (FONT_W + 1) * 2) / 2;
    if (cx > s_disp_w) cx = 4;
    __draw_text(cx, 210, "PRESS ANY BUTTON", COL_WHITE, 1);

    s_disp_fb->x_start = 0;
    s_disp_fb->y_start = 0;
    s_disp_fb->width   = s_disp_w;
    s_disp_fb->height  = s_disp_h;
    tdl_disp_dev_flush(s_disp, s_disp_fb);
}

static void __display_init(void)
{
    s_disp = tdl_disp_find_dev(GAME_DISPLAY_NAME);
    if (s_disp == NULL) {
        PR_NOTICE("GAME: display '%s' not found, HUD disabled", GAME_DISPLAY_NAME);
        return;
    }
    tdl_disp_dev_open(s_disp);
    tdl_disp_set_brightness(s_disp, 80);

    TDL_DISP_DEV_INFO_T info;
    tdl_disp_dev_get_info(s_disp, &info);
    s_disp_w    = info.width;
    s_disp_h    = info.height;
    s_disp_swap = info.is_swap;

    uint32_t fb_size = (uint32_t)s_disp_w * s_disp_h * 2;
    s_disp_fb = tdl_disp_create_frame_buff(DISP_FB_TP_PSRAM, fb_size);
    if (s_disp_fb == NULL) {
        s_disp_fb = tdl_disp_create_frame_buff(DISP_FB_TP_SRAM, fb_size);
    }
    if (s_disp_fb == NULL) {
        PR_ERR("GAME: display framebuffer alloc failed, HUD disabled");
        s_disp = NULL;
        return;
    }
    s_disp_fb->fmt    = info.fmt;
    s_disp_fb->width  = s_disp_w;
    s_disp_fb->height = s_disp_h;
    PR_NOTICE("GAME: display ready %ux%u", s_disp_w, s_disp_h);
}

#else /* !GAME_USE_DISPLAY */

static inline void __display_init(void) {}
static inline void __display_hud(void) {}
static inline void __display_game_over(void) {}

#endif /* GAME_USE_DISPLAY */

/* ── Battle mode ────────────────────────────────────────────────────────── */

typedef struct {
    bool         active;
    int16_t      pos;
    int8_t       dir;    /* +1 = toward high index, -1 = toward low index */
    GAME_COLOR_E color;
} BTL_ENT_T;

typedef struct {
    BTL_ENT_T   bullets[GAME_MAX_BULLETS];
    BTL_ENT_T   blocks[GAME_BATTLE_OBSTACLES];
    uint8_t     ammo;       /* remaining shots           */
    uint8_t     spawned;    /* blocks generated so far   */
    uint8_t     cleared;    /* blocks eliminated         */
    bool        won;
    GAME_COLOR_E clr;       /* player color              */
    int16_t      base;      /* bullet origin (center)    */
    int8_t       bul_dir;   /* bullet travel direction   */
    int16_t      far;       /* block spawn (far end)     */
    int8_t       blk_dir;   /* block travel direction    */
    int16_t      lo;        /* territory lower bound     */
    int16_t      hi;        /* territory upper bound     */
} BTL_PLAYER_T;

/* Forward declarations for functions defined later in this file */
static void __countdown(void);
static void __wait_for_restart(void);

static void __btl_init(BTL_PLAYER_T *p, GAME_COLOR_E clr,
                       int16_t base, int8_t bul_dir,
                       int16_t far,  int8_t blk_dir,
                       int16_t lo,   int16_t hi)
{
    memset(p, 0, sizeof(*p));
    p->ammo    = GAME_BATTLE_AMMO;
    p->clr     = clr;
    p->base    = base;
    p->bul_dir = bul_dir;
    p->far     = far;
    p->blk_dir = blk_dir;
    p->lo      = lo;
    p->hi      = hi;
}

static void __btl_shoot(BTL_PLAYER_T *p)
{
    if (p->ammo == 0) return;
    for (int i = 0; i < GAME_MAX_BULLETS; i++) {
        if (!p->bullets[i].active) {
            p->bullets[i].active = true;
            p->bullets[i].pos    = p->base;
            p->bullets[i].dir    = p->bul_dir;
            p->bullets[i].color  = p->clr;
            p->ammo--;
            __play_laser();
            __play_sfx(&s_sfx_shoot);
            return;
        }
    }
}

static void __btl_move_bullets(BTL_PLAYER_T *p)
{
    for (int i = 0; i < GAME_MAX_BULLETS; i++) {
        if (!p->bullets[i].active) continue;
        p->bullets[i].pos += p->bullets[i].dir;
        if (p->bullets[i].pos < p->lo || p->bullets[i].pos > p->hi) {
            p->bullets[i].active = false;
        }
    }
}

static void __btl_move_blocks(BTL_PLAYER_T *p)
{
    for (int i = 0; i < GAME_BATTLE_OBSTACLES; i++) {
        if (!p->blocks[i].active) continue;
        p->blocks[i].pos += p->blocks[i].dir;
        if (p->blocks[i].pos < p->lo || p->blocks[i].pos > p->hi) {
            p->blocks[i].active = false;
        }
    }
}

static void __btl_collide(BTL_PLAYER_T *p)
{
    for (int bi = 0; bi < GAME_MAX_BULLETS; bi++) {
        if (!p->bullets[bi].active) continue;
        for (int bk = 0; bk < GAME_BATTLE_OBSTACLES; bk++) {
            if (!p->blocks[bk].active) continue;
            if (p->bullets[bi].pos != p->blocks[bk].pos) continue;
            p->bullets[bi].active = false;
            p->blocks[bk].active  = false;
            p->cleared++;
            int16_t fpos = p->bullets[bi].pos;
            if (fpos >= 0 && fpos < (int16_t)s_led_count) {
                s_flash[fpos] = 4;
            }
            __play_sfx(&s_sfx_hit);
            break;
        }
    }
}

static void __btl_spawn_block(BTL_PLAYER_T *p)
{
    if (p->spawned >= GAME_BATTLE_OBSTACLES) return;
    for (int i = 0; i < GAME_BATTLE_OBSTACLES; i++) {
        if (p->blocks[i].active && p->blocks[i].pos == p->far) return;
    }
    for (int i = 0; i < GAME_BATTLE_OBSTACLES; i++) {
        if (!p->blocks[i].active) {
            p->blocks[i].active = true;
            p->blocks[i].pos    = p->far;
            p->blocks[i].dir    = p->blk_dir;
            p->blocks[i].color  = p->clr;
            p->spawned++;
            return;
        }
    }
}

static void __btl_render_player(BTL_PLAYER_T *p)
{
    uint8_t r, g, b;
    __color_to_rgb(p->clr, &r, &g, &b);
    /* Blocks: half brightness so bullets are visually distinct */
    for (int i = 0; i < GAME_BATTLE_OBSTACLES; i++) {
        if (!p->blocks[i].active) continue;
        int16_t pos = p->blocks[i].pos;
        if (pos < p->lo || pos > p->hi) continue;
        __set_rgb_bri(&s_strip[pos], r, g, b, (uint8_t)(s_brightness_level * 5));
    }
    /* Bullets: full game brightness */
    for (int i = 0; i < GAME_MAX_BULLETS; i++) {
        if (!p->bullets[i].active) continue;
        int16_t pos = p->bullets[i].pos;
        if (pos < p->lo || pos > p->hi) continue;
        __set_rgb(&s_strip[pos], r, g, b);
    }
}

/* Victory beam: winner's 5-LED shot sweeps full strip, clears all blocks */
static void __btl_finisher(BTL_PLAYER_T *winner, BTL_PLAYER_T *loser)
{
    __play_sfx(&s_sfx_go);
    tal_system_sleep(300);
    __play_sfx(&s_sfx_go);

    /* P1 fires left  (bul_dir==-1) → beam starts at 0,   sweeps right to N-1.
       P2 fires right (bul_dir==+1) → beam starts at N-1, sweeps left  to 0. */
    bool    p1_won = (winner->bul_dir == -1);
    int16_t pos    = p1_won ? 0 : (int16_t)(s_led_count - 1);
    int8_t  dir    = p1_won ? +1 : -1;
    int16_t center  = (int16_t)(s_led_count / 2);
    uint8_t wr, wg, wb;
    __color_to_rgb(winner->clr, &wr, &wg, &wb);

    while (pos >= 0 && pos < (int16_t)s_led_count) {
        /* Beam clears every block and bullet it touches */
        for (int i = 0; i < GAME_BATTLE_OBSTACLES; i++) {
            if (winner->blocks[i].active && winner->blocks[i].pos == pos)
                winner->blocks[i].active = false;
            if (loser->blocks[i].active && loser->blocks[i].pos == pos)
                loser->blocks[i].active = false;
        }
        for (int i = 0; i < GAME_MAX_BULLETS; i++) {
            if (winner->bullets[i].active && winner->bullets[i].pos == pos)
                winner->bullets[i].active = false;
            if (loser->bullets[i].active && loser->bullets[i].pos == pos)
                loser->bullets[i].active = false;
        }

        /* Build frame: remaining blocks */
        PIXEL_COLOR_T black = {0};
        for (int i = 0; i < (int)s_led_count; i++) s_strip[i] = black;

        uint8_t r, g, b;
        __color_to_rgb(winner->clr, &r, &g, &b);
        for (int i = 0; i < GAME_BATTLE_OBSTACLES; i++) {
            if (winner->blocks[i].active)
                __set_rgb(&s_strip[winner->blocks[i].pos], r, g, b);
        }
        __color_to_rgb(loser->clr, &r, &g, &b);
        for (int i = 0; i < GAME_BATTLE_OBSTACLES; i++) {
            if (loser->blocks[i].active)
                __set_rgb(&s_strip[loser->blocks[i].pos], r, g, b);
        }

        /* Center blue marker */
        __set_rgb_bri(&s_strip[center - 1], 0, 0, 255, 50);
        __set_rgb_bri(&s_strip[center],     0, 0, 255, 50);

        /* 5-LED beam: white head + winner-color tail */
        for (int bk = 0; bk < 5; bk++) {
            int16_t bp = (int16_t)(pos - dir * bk);
            if (bp < 0 || bp >= (int16_t)s_led_count) continue;
            uint8_t v = (uint8_t)(255 - bk * 45);
            if (bk == 0) {
                __set_rgb_bri(&s_strip[bp], 255, 255, 255, 100);
            } else {
                __set_rgb_bri(&s_strip[bp],
                    (uint8_t)((uint32_t)wr * v / 255),
                    (uint8_t)((uint32_t)wg * v / 255),
                    (uint8_t)((uint32_t)wb * v / 255), 100);
            }
        }

        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(8);
        pos += dir;
    }

    /* 3× winner-color flash */
    for (int f = 0; f < 3; f++) {
        for (int i = 0; i < (int)s_led_count; i++) {
            __set_rgb_bri(&s_strip[i], wr, wg, wb, 80);
        }
        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(300);
        __strip_black();
        tal_system_sleep(200);
    }
}

static void __battle_run(void)
{
    PR_NOTICE("GAME: ===== BATTLE MODE =====");
    __play_sfx(&s_sfx_go);

    int16_t center = (int16_t)(s_led_count / 2);

    BTL_PLAYER_T red, yellow;
    /* P1 Red:    cannon = center-1 (left blue LED), fires toward LED 0 (dir=-1).
                  Enemy blocks spawn at LED 1, march toward center (dir=+1).
                  Territory: 1 .. center-1. */
    __btl_init(&red,    GCOLOR_RED,
               center - 1, -1,
               1,           +1,
               1,           center - 1);

    /* P2 Yellow: cannon = center (right blue LED), fires toward LED N-1 (dir=+1).
                  Enemy blocks spawn at LED N-2, march toward center (dir=-1).
                  Territory: center .. N-2. */
    __btl_init(&yellow, GCOLOR_YELLOW,
               center,                     +1,
               (int16_t)(s_led_count - 2), -1,
               center, (int16_t)(s_led_count - 2));

    __countdown();
    memset(s_flash, 0, sizeof(s_flash));

    uint32_t last_bul_ms   = tal_system_get_millisecond();
    uint32_t last_blk_ms   = last_bul_ms;
    uint32_t last_spawn_ms = last_bul_ms;
    uint32_t last_rend_ms  = last_bul_ms;

    uint32_t fall_ms  = FALL_TABLE[0];
    uint32_t spawn_ms = SPAWN_TABLE[0];

    while (!red.won && !yellow.won) {
        uint32_t now = tal_system_get_millisecond();

        /* Shots: P44(RED)=P1 red, P45(GREEN)/P46(BLUE)=P2 yellow */
        GAME_COLOR_E shot = s_pending_shot;
        if (shot != GCOLOR_NONE) {
            s_pending_shot = GCOLOR_NONE;
            if (shot == GCOLOR_RED)                                  __btl_shoot(&red);
            if (shot == GCOLOR_GREEN || shot == GCOLOR_BLUE ||
                shot == GCOLOR_YELLOW)                               __btl_shoot(&yellow);
        }

        /* Move bullets + collide */
        if (now - last_bul_ms >= GAME_BULLET_SPEED_MS) {
            __btl_move_bullets(&red);
            __btl_move_bullets(&yellow);
            __btl_collide(&red);
            __btl_collide(&yellow);
            last_bul_ms = now;
        }

        /* Move blocks + collide */
        if (now - last_blk_ms >= fall_ms) {
            __btl_move_blocks(&red);
            __btl_move_blocks(&yellow);
            __btl_collide(&red);
            __btl_collide(&yellow);
            last_blk_ms = now;
        }

        /* Spawn blocks */
        if (now - last_spawn_ms >= spawn_ms) {
            __btl_spawn_block(&red);
            __btl_spawn_block(&yellow);
            last_spawn_ms = now;
        }

        /* Win: first to clear 20 blocks */
        if (red.cleared    >= GAME_BATTLE_OBSTACLES) red.won    = true;
        if (yellow.cleared >= GAME_BATTLE_OBSTACLES) yellow.won = true;

        /* Render */
        if (now - last_rend_ms >= GAME_RENDER_TICK_MS) {
            PIXEL_COLOR_T black = {0};
            for (int i = 0; i < (int)s_led_count; i++) s_strip[i] = black;

            __btl_render_player(&red);
            __btl_render_player(&yellow);

            /* Flash overlay */
            for (int i = 0; i < (int)s_led_count; i++) {
                if (s_flash[i] > 0) {
                    __set_rgb(&s_strip[i], 255, 255, 255);
                    s_flash[i]--;
                }
            }

            /* Blue zone divider (center-1 and center) */
            uint32_t ph   = (now / 8) % 256;
            uint8_t  bwv  = (ph < 128) ? (uint8_t)(ph * 2) : (uint8_t)((255 - ph) * 2);
            uint8_t  bbri = (uint8_t)(20 + (uint32_t)bwv * 50 / 255);
            __set_rgb_bri(&s_strip[center - 1], 0, 0, 255, bbri);
            __set_rgb_bri(&s_strip[center],     0, 0, 255, bbri);

            /* Health indicators: P1 green at LED 0, P2 green at LED N-1 */
            uint32_t hph  = (now / 10) % 256;
            uint8_t  hwv  = (hph < 128) ? (uint8_t)(hph * 2) : (uint8_t)((255 - hph) * 2);
            uint8_t  hbri = (uint8_t)(25 + (uint32_t)hwv * 75 / 255);
            __set_rgb_bri(&s_strip[0],                    0, 255, 0, hbri);
            __set_rgb_bri(&s_strip[(int)s_led_count - 1], 0, 255, 0, hbri);

            if (s_pixel) {
                tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
                tdl_pixel_dev_refresh(s_pixel);
            }
            last_rend_ms = now;
        }

        tal_system_sleep(1);
    }

    /* ── Winner prompt: flash winner's side, any button fires the laser ── */
    BTL_PLAYER_T *winner = red.won ? &red : &yellow;
    BTL_PLAYER_T *loser  = red.won ? &yellow : &red;

    PR_NOTICE("GAME: %s WINS — press any button to fire laser",
              red.won ? "RED P1" : "YELLOW P2");
    __play_sfx(&s_sfx_go);
    tal_system_sleep(200);
    __play_sfx(&s_sfx_go);

    s_pending_shot = GCOLOR_NONE;

    while (1) {
        if (s_pending_shot != GCOLOR_NONE) {
            s_pending_shot = GCOLOR_NONE;
            break;
        }

        uint32_t now  = tal_system_get_millisecond();
        uint32_t tick = (now / 150) & 1u;

        PIXEL_COLOR_T black = {0};
        for (int i = 0; i < (int)s_led_count; i++) s_strip[i] = black;

        /* Winner's territory: rapid flash */
        if (tick) {
            uint8_t wr, wg, wb;
            __color_to_rgb(winner->clr, &wr, &wg, &wb);
            for (int16_t i = winner->lo; i <= winner->hi; i++) {
                __set_rgb_bri(&s_strip[i], wr, wg, wb, 70);
            }
        }
        /* Loser's territory: dim static */
        {
            uint8_t lr, lg, lb;
            __color_to_rgb(loser->clr, &lr, &lg, &lb);
            for (int16_t i = loser->lo; i <= loser->hi; i++) {
                __set_rgb_bri(&s_strip[i], lr, lg, lb, 20);
            }
        }
        /* Center blue + health indicators */
        __set_rgb_bri(&s_strip[center - 1], 0, 0, 255, 50);
        __set_rgb_bri(&s_strip[center],     0, 0, 255, 50);
        __set_rgb_bri(&s_strip[0],                    0, 255, 0, 60);
        __set_rgb_bri(&s_strip[(int)s_led_count - 1], 0, 255, 0, 60);

        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(15);
    }

    __btl_finisher(winner, loser);
    __wait_for_restart();
}

/* ── Battle-ready animation (P36 long pressed) ────────────────────────── */
static void __battle_ready_loop(void)
{
    PR_NOTICE("GAME: BATTLE READY — press any button to start battle");
    __play_sfx(&s_sfx_go);
    s_pending_shot = GCOLOR_NONE;

    uint32_t anim_start = tal_system_get_millisecond();
    int16_t  center     = (int16_t)(s_led_count / 2);
    /* half = usable LEDs from edge of center pair to strip end */
    int16_t  half       = (int16_t)(center - 1);
    const int     TAIL   = 5;
    const uint32_t PERIOD = 900; /* ms for comet to sweep from center to edge */

    while (1) {
        uint32_t now = tal_system_get_millisecond();

        /* Any short press → enter battle */
        if (s_pending_shot != GCOLOR_NONE) {
            s_pending_shot      = GCOLOR_NONE;
            s_enter_battle_mode = true;
            s_btl_stage         = 0;
            break;
        }

        /* P46 long again → cancel back to single-player */
        if (s_btl_stage == 2) {
            s_btl_stage = 0;
            __play_sfx(&s_sfx_count);
            break;
        }

        /* Clear strip */
        PIXEL_COLOR_T black = {0};
        for (int i = 0; i < (int)s_led_count; i++) s_strip[i] = black;

        /* Center 2 LEDs: blue breathing */
        uint32_t ph   = (now / 6) % 256;
        uint8_t  wave = (ph < 128) ? (uint8_t)(ph * 2) : (uint8_t)((255 - ph) * 2);
        uint8_t  bbri = (uint8_t)(30 + (uint32_t)wave * 70 / 255);
        __set_rgb_bri(&s_strip[center - 1], 0, 0, 255, bbri);
        __set_rgb_bri(&s_strip[center],     0, 0, 255, bbri);

        /* Yellow flame comet sweeping outward from center to both ends */
        uint32_t elapsed  = (now - anim_start) % PERIOD;
        int16_t  head_off = (half > 0) ?
                            (int16_t)((uint32_t)elapsed * (uint32_t)half / PERIOD) : 0;

        for (int t = 0; t < TAIL; t++) {
            int16_t off = (int16_t)(head_off - t);
            if (off < 0) continue;
            uint8_t v = (uint8_t)(200 - t * 36);

            /* Left side: center-2, center-3, ... toward 0 */
            int16_t lpos = (int16_t)(center - 2 - off);
            if (lpos >= 0) {
                __set_rgb_bri(&s_strip[lpos], 255, 120, 0, v);
            }
            /* Right side: center+1, center+2, ... toward N-1 */
            int16_t rpos = (int16_t)(center + 1 + off);
            if (rpos < (int16_t)s_led_count) {
                __set_rgb_bri(&s_strip[rpos], 255, 120, 0, v);
            }
        }

        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(15);
    }
}

/* ── Button input ──────────────────────────────────────────────────────── */
static void __btn_cb(char *name, TDL_BUTTON_TOUCH_EVENT_E event, void *argc)
{
    (void)argc;

    /* ── Long-press ──────────────────────────────────────────────────────── */
    if (event == TDL_BUTTON_LONG_PRESS_START) {
        if (strcmp(name, BUTTON_NAME) == 0) {
            /* P44 long → strip length mode */
            s_enter_strip_len_mode = true;
            return;
        }
#if defined(BUTTON_NAME_2)
        if (strcmp(name, BUTTON_NAME_2) == 0) {
            /* P45 long → brightness mode */
            s_enter_brightness_mode = true;
            return;
        }
#endif
#if defined(BUTTON_NAME_3)
        if (strcmp(name, BUTTON_NAME_3) == 0) {
            /* P46 long → BATTLE_READY (or cancel if already in ready) */
            s_btl_stage = 2;
            return;
        }
#endif
        return;
    }

    if (event != TDL_BUTTON_PRESS_DOWN) return;

    /* ── Short-press: each button fires its color ─────────────────────────── */
    if (strcmp(name, BUTTON_NAME) == 0) {
        s_pending_shot = GCOLOR_RED;
        return;
    }
#if defined(BUTTON_NAME_2)
    if (strcmp(name, BUTTON_NAME_2) == 0) {
        s_pending_shot = GCOLOR_GREEN;
        return;
    }
#endif
#if defined(BUTTON_NAME_3)
    if (strcmp(name, BUTTON_NAME_3) == 0) {
        s_pending_shot = GCOLOR_BLUE;
        return;
    }
#endif
}

static void __buttons_init(void)
{
    TDL_BUTTON_CFG_T cfg = {
        .long_start_valid_time    = 3000,
        .long_keep_timer          = 0,
        .button_debounce_time     = 30,
        .button_repeat_valid_count = 0,
        .button_repeat_valid_time  = 0,
    };

    if (tdl_button_create(BUTTON_NAME, &cfg, &s_btn_r) == OPRT_OK) {
        tdl_button_event_register(s_btn_r, TDL_BUTTON_PRESS_DOWN, __btn_cb);
        tdl_button_event_register(s_btn_r, TDL_BUTTON_LONG_PRESS_START, __btn_cb);
        PR_NOTICE("GAME: button R = %s (long 3s → strip length)", BUTTON_NAME);
    }
#if defined(BUTTON_NAME_2)
    if (tdl_button_create(BUTTON_NAME_2, &cfg, &s_btn_g) == OPRT_OK) {
        tdl_button_event_register(s_btn_g, TDL_BUTTON_PRESS_DOWN, __btn_cb);
        tdl_button_event_register(s_btn_g, TDL_BUTTON_LONG_PRESS_START, __btn_cb);
        PR_NOTICE("GAME: button G = %s (long 3s → brightness)", BUTTON_NAME_2);
    }
#endif
#if defined(BUTTON_NAME_3)
    if (tdl_button_create(BUTTON_NAME_3, &cfg, &s_btn_b) == OPRT_OK) {
        tdl_button_event_register(s_btn_b, TDL_BUTTON_PRESS_DOWN, __btn_cb);
        tdl_button_event_register(s_btn_b, TDL_BUTTON_LONG_PRESS_START, __btn_cb);
        PR_NOTICE("GAME: button B = %s (short=blue shot, long 3s=battle mode)", BUTTON_NAME_3);
    }
#endif
}

/* ── Pixel device init ─────────────────────────────────────────────────── */
static OPERATE_RET __pixel_reopen(uint16_t n)
{
    __normalize_strip_len(&n);
    if (s_pixel == NULL) {
        return OPRT_COM_ERROR;
    }

    tdl_pixel_dev_close(s_pixel);

    PIXEL_DEV_CONFIG_T cfg = {
        .pixel_num        = n,
        .pixel_resolution = GAME_COLOR_RES,
    };
    if (tdl_pixel_dev_open(s_pixel, &cfg) != OPRT_OK) {
        PR_ERR("GAME: pixel reopen failed len=%u", (unsigned)n);
        cfg.pixel_num = s_led_count;
        (void)tdl_pixel_dev_open(s_pixel, &cfg);
        return OPRT_COM_ERROR;
    }
    s_led_count = n;
    PR_NOTICE("GAME: pixel reopened, %u LEDs", (unsigned)s_led_count);
    return OPRT_OK;
}

static OPERATE_RET __pixel_init(void)
{
    char name[32] = "pixel";
#if defined(PIXEL_DEVICE_NAME)
    strncpy(name, PIXEL_DEVICE_NAME, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
#endif

    if (tdl_pixel_dev_find(name, &s_pixel) != OPRT_OK || s_pixel == NULL) {
        PR_ERR("GAME: pixel device '%s' not found", name);
        return OPRT_COM_ERROR;
    }

    s_led_count = GAME_LED_DEFAULT;
    __normalize_strip_len(&s_led_count);

    PIXEL_DEV_CONFIG_T cfg = {
        .pixel_num        = s_led_count,
        .pixel_resolution = GAME_COLOR_RES,
    };
    if (tdl_pixel_dev_open(s_pixel, &cfg) != OPRT_OK) {
        PR_ERR("GAME: pixel open failed");
        s_pixel = NULL;
        return OPRT_COM_ERROR;
    }
    PR_NOTICE("GAME: pixel ready, %u LEDs", (unsigned)s_led_count);
    return OPRT_OK;
}

/* ── Game state management ─────────────────────────────────────────────── */
static void __update_speed(void)
{
    uint32_t idx = (uint32_t)(s_game.level - 1);
    if (idx >= SPEED_TABLE_LEN) idx = SPEED_TABLE_LEN - 1;
    s_game.spawn_interval_ms = SPAWN_TABLE[idx];
    s_game.fall_interval_ms  = FALL_TABLE[idx];
}

static void __check_level_up(void)
{
    uint8_t target_level = (uint8_t)(s_game.score / GAME_LEVEL_UP_SCORE) + 1;
    if (target_level > GAME_MAX_LEVEL) target_level = GAME_MAX_LEVEL;
    if (target_level > s_game.level) {
        s_game.level = target_level;
        __update_speed();
        /* Re-apply skill speed boost if active (overridden by __update_speed) */
        if (s_skill_speed_boost) {
            if (s_game.fall_interval_ms > 100)  s_game.fall_interval_ms  /= 2;
            if (s_game.fall_interval_ms  < 100) s_game.fall_interval_ms   = 100;
            if (s_game.spawn_interval_ms > 400) s_game.spawn_interval_ms /= 2;
            if (s_game.spawn_interval_ms < 400) s_game.spawn_interval_ms  = 400;
        }
        PR_NOTICE("GAME: LEVEL UP! level=%u spawn=%ums fall=%ums",
                  s_game.level, s_game.spawn_interval_ms, s_game.fall_interval_ms);
    }
}

static void __reset_game(void)
{
    memset(&s_game, 0, sizeof(s_game));
    s_game.lives = GAME_MAX_LIVES;
    s_game.level = 1;
    s_game.combo = 0;
    __update_speed();
    memset(s_flash, 0, sizeof(s_flash));
    s_pending_shot  = GCOLOR_NONE;
    s_health_count  = GAME_HEALTH_INIT;
    s_sp_combo      = 0;
    s_game_won      = false;
    s_skill_charged    = false;
    s_skill_speed_boost = false;
    s_miss_streak      = 0;
}

/* ── Countdown animation ───────────────────────────────────────────────── */
/* Rainbow meteor: 8-LED comet streaks from LED 0 → N-1, dark behind it.  */
static void __countdown(void)
{
    __play_sfx(&s_sfx_go);

    uint8_t bri = (uint8_t)(s_brightness_level * 10);
    if (bri < 20) bri = 20;

    /* step_ms: target ~900ms total including tail exit */
    int16_t  total     = (int16_t)(s_led_count + 8);
    uint32_t step_ms   = 900U / (uint32_t)total;
    if (step_ms < 2) step_ms = 2;

    for (int16_t head = 0; head < total; head++) {
        /* Clear strip each frame — meteor leaves darkness behind */
        PIXEL_COLOR_T black = {0};
        for (int i = 0; i < (int)s_led_count; i++) s_strip[i] = black;

        /* 8-LED rainbow tail: head is brightest, tail fades to black */
        for (int t = 0; t < 8; t++) {
            int16_t pos = (int16_t)(head - t);
            if (pos < 0 || pos >= (int16_t)s_led_count) continue;

            /* Each tail LED gets its own hue for rainbow sweep effect */
            uint16_t hue = (uint16_t)((uint32_t)pos * 360U / s_led_count);
            uint8_t  r, g, b;
            __hsv_to_rgb(hue, 255, 255, &r, &g, &b);

            /* Exponential-ish fade: head full, tip nearly off */
            uint8_t v = (uint8_t)((uint32_t)bri * (uint32_t)(8 - t) * (8 - t) / 64);
            if (v < 1 && t < 7) v = 1;
            __set_rgb_bri(&s_strip[pos], r, g, b, v);
        }

        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(step_ms);
    }

    __strip_black();
    tal_system_sleep(40);
}

/* ── Strip length selection (P44 long 3s; P45 +30 / P46 -30; P44 short save) ─ */
static void __strip_length_mode(void)
{
    bool cancelled = false;

    PR_NOTICE("GAME: >>> strip length mode (current=%u)", (unsigned)s_led_count);
    s_enter_strip_len_mode = false;
    s_pending_shot         = GCOLOR_NONE;

    uint16_t preview = s_led_count;
    __normalize_strip_len(&preview);

    __play_sfx(&s_sfx_go);

    while (1) {
        uint32_t now = tal_system_get_millisecond();

        GAME_COLOR_E shot = s_pending_shot;
        if (shot != GCOLOR_NONE) {
            s_pending_shot = GCOLOR_NONE;
            if (shot == GCOLOR_RED) {
                /* P44 short → save and exit */
                break;
            } else if (shot == GCOLOR_GREEN) {
                /* P45 → +30 */
                if (preview <= (uint16_t)(GAME_LED_MAX - GAME_LED_STEP)) {
                    preview = (uint16_t)(preview + GAME_LED_STEP);
                }
                __play_sfx(&s_sfx_count);
                PR_NOTICE("GAME: strip preview=%u", (unsigned)preview);
            } else if (shot == GCOLOR_BLUE) {
                /* P46 → -30 */
                if (preview >= (uint16_t)(GAME_LED_MIN + GAME_LED_STEP)) {
                    preview = (uint16_t)(preview - GAME_LED_STEP);
                }
                __play_sfx(&s_sfx_count);
                PR_NOTICE("GAME: strip preview=%u", (unsigned)preview);
            }
        }

        if (s_enter_strip_len_mode) {
            /* Second long P44 → cancel without saving */
            s_enter_strip_len_mode = false;
            cancelled = true;
            break;
        }

        /* Preview: teal playfield + white ticks for each 30-LED step from 150 */
        PIXEL_COLOR_T black = {0};
        for (int i = 0; i < (int)s_led_count; i++) {
            s_strip[i] = black;
        }
        for (int i = GAME_FLAME_ZONE; i < (int)s_led_count; i++) {
            __set_rgb(&s_strip[i], 0, 50, 80);
        }
        {
            int steps = (int)(preview - GAME_LED_MIN) / (int)GAME_LED_STEP + 1;
            for (int s = 0; s < steps; s++) {
                int idx = GAME_FLAME_ZONE + s;
                if (idx < (int)s_led_count) {
                    __set_rgb(&s_strip[idx], 255, 255, 255);
                }
            }
        }
        /* Hue marker at far end of *preview* (clamped to visible strip) */
        {
            int end_idx = (int)preview - 1;
            if (end_idx >= (int)GAME_FLAME_ZONE && end_idx < (int)s_led_count) {
                uint16_t hue = (uint16_t)((now / 8) % 360);
                uint8_t rr, gg, bb;
                __hsv_to_rgb(hue, 255, 255, &rr, &gg, &bb);
                __set_rgb(&s_strip[end_idx], rr, gg, bb);
            }
        }

        __render_flame(false);

        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(15);
    }

    if (!cancelled) {
        __normalize_strip_len(&preview);
        if (preview != s_led_count) {
            if (__pixel_reopen(preview) == OPRT_OK) {
                __clamp_entities_to_strip();
                memset(s_flash, 0, sizeof(s_flash));
            }
        }
    }

    __play_sfx(&s_sfx_go);
    s_pending_shot         = GCOLOR_NONE;
    s_enter_strip_len_mode = false;
    PR_NOTICE("GAME: <<< strip length mode, len=%u%s", (unsigned)s_led_count,
              cancelled ? " (cancelled)" : "");
}

/* ── Brightness selection mode ─────────────────────────────────────────── */
static void __brightness_mode(void)
{
    PR_NOTICE("GAME: >>> brightness mode, level=%u", s_brightness_level);
    s_enter_brightness_mode = false;
    s_pending_shot = GCOLOR_NONE;

    __play_sfx(&s_sfx_go);

    while (1) {
        uint32_t now = tal_system_get_millisecond();

        /* Check button input */
        GAME_COLOR_E shot = s_pending_shot;
        if (shot != GCOLOR_NONE) {
            s_pending_shot = GCOLOR_NONE;

            if (shot == GCOLOR_GREEN) {
                /* P45 short press → exit */
                break;
            } else if (shot == GCOLOR_RED) {
                /* P44 → brightness up */
                if (s_brightness_level < 10) {
                    s_brightness_level++;
                    __play_sfx(&s_sfx_count);
                }
                PR_NOTICE("GAME: brightness+ level=%u", s_brightness_level);
            } else if (shot == GCOLOR_BLUE) {
                /* P46 → brightness down */
                if (s_brightness_level > 1) {
                    s_brightness_level--;
                    __play_sfx(&s_sfx_count);
                }
                PR_NOTICE("GAME: brightness- level=%u", s_brightness_level);
            }
        }

        /* P45 long press again also exits */
        if (s_enter_brightness_mode) {
            s_enter_brightness_mode = false;
            break;
        }

        /* Rainbow flowing animation at current brightness */
        for (int i = 0; i < (int)s_led_count; i++) {
            uint16_t hue = (uint16_t)((i * 360 / (int)s_led_count + now / 10) % 360);
            uint8_t r, g, b;
            __hsv_to_rgb(hue, 255, 255, &r, &g, &b);
            __set_rgb(&s_strip[i], r, g, b);
        }

        /* Show brightness level: first N of every 18 LEDs are brighter */
        /* Use bottom 10 LEDs as level indicator (white dots) */
        for (int i = 0; i < 10; i++) {
            if (i < (int)s_brightness_level) {
                __set_rgb(&s_strip[i], 255, 255, 255);
            }
        }

        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }

        tal_system_sleep(15);
    }

    __play_sfx(&s_sfx_go);
    s_pending_shot = GCOLOR_NONE;
    s_enter_brightness_mode = false;
    PR_NOTICE("GAME: <<< brightness mode, level=%u (%u%%)", s_brightness_level, s_brightness_level * 10);
}

/* ── Game-over sequence ────────────────────────────────────────────────── */
static void __game_over_sequence(void)
{
    PR_NOTICE("GAME: ===== GAME OVER ===== score=%u level=%u", s_game.score, s_game.level);
    __play_sfx(&s_sfx_over);

    /* Flash strip red 3 times */
    for (int i = 0; i < 3; i++) {
        __strip_solid(255, 0, 0);
        tal_system_sleep(250);
        __strip_black();
        tal_system_sleep(200);
    }

    __display_game_over();
}

/* ── Victory sweep animation (single-player win) ──────────────────────── */
static void __victory_sweep(void)
{
    PR_NOTICE("GAME: ===== VICTORY ===== score=%u", s_game.score);
    __play_sfx(&s_sfx_go);
    tal_system_sleep(300);
    __play_sfx(&s_sfx_go);

    /* 5-LED white beam sweeps bottom→top, clearing all blocks in path */
    int16_t beam = 0;
    while (beam < (int16_t)s_led_count + 5) {
        /* Deactivate blocks that the beam has passed */
        for (int i = 0; i < GAME_MAX_BLOCKS; i++) {
            if (s_game.blocks[i].active && s_game.blocks[i].pos <= beam) {
                s_game.blocks[i].active = false;
            }
        }
        /* Full green base */
        uint8_t gbri = (uint8_t)(s_brightness_level * 10);
        for (int i = 0; i < (int)s_led_count; i++) {
            __set_rgb_bri(&s_strip[i], 0, 255, 0, gbri);
        }
        /* Beam: 5 LEDs, brightest at head */
        for (int b = 0; b < 5; b++) {
            int16_t bp = (int16_t)(beam - b);
            if (bp >= 0 && bp < (int16_t)s_led_count) {
                uint8_t v = (uint8_t)(255 - b * 45);
                __set_rgb_bri(&s_strip[bp], v, v, v, 100);
            }
        }
        if (s_pixel) {
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(12);
        beam++;
    }
    /* Hold full green */
    for (int i = 0; i < (int)s_led_count; i++) {
        __set_rgb_bri(&s_strip[i], 0, 255, 0, (uint8_t)(s_brightness_level * 10));
    }
    if (s_pixel) {
        tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
        tdl_pixel_dev_refresh(s_pixel);
    }
    tal_system_sleep(1500);
}

static void __wait_for_restart(void)
{
    s_pending_shot = GCOLOR_NONE;
    PR_NOTICE("GAME: press any button to restart");
    while (s_pending_shot == GCOLOR_NONE) {
        __render_flame(false);
        if (s_pixel) {
            PIXEL_COLOR_T black = {0};
            for (int i = GAME_FLAME_ZONE; i < (int)s_led_count; i++) {
                s_strip[i] = black;
            }
            tdl_pixel_set_multi_color(s_pixel, 0, s_led_count, s_strip);
            tdl_pixel_dev_refresh(s_pixel);
        }
        tal_system_sleep(80);
    }
    s_pending_shot = GCOLOR_NONE;
}

/* ── Main entry ────────────────────────────────────────────────────────── */
void game_shooter_run(void)
{
    /* One-time hardware init */
    if (__pixel_init() != OPRT_OK) {
        PR_ERR("GAME: pixel init failed, halting");
        while (1) tal_system_sleep(500);
    }
    __buttons_init();
    __display_init();
    __audio_init();

    /* Seed RNG */
    s_rng = tal_system_get_millisecond() ^ 0xDEAD;

    /* Outer loop: each iteration is one full game (single or battle) */
    while (1) {
        /* P46 long-pressed → show battle-ready animation, then enter battle */
        if (s_btl_stage == 2) {
            s_btl_stage = 0;
            s_game_mode = GAME_MODE_BATTLE;
            __battle_ready_loop();           /* sets s_enter_battle_mode on any press */
            if (s_enter_battle_mode) {
                s_enter_battle_mode = false;
                __battle_run();
            }
            s_game_mode    = GAME_MODE_SINGLE;
            s_pending_shot = GCOLOR_NONE;
            continue;
        }

        s_game_mode = GAME_MODE_SINGLE;
        __reset_game();
        __countdown();
        __display_hud();

        /* Timing state */
        uint32_t last_bullet_ms  = tal_system_get_millisecond();
        uint32_t last_fall_ms    = last_bullet_ms;
        uint32_t last_spawn_ms   = last_bullet_ms;
        uint32_t last_render_ms  = last_bullet_ms;
        uint32_t last_display_ms = last_bullet_ms;

        /* ── Inner game loop ──────────────────────────── */
        while (!s_game.game_over) {
            uint32_t now = tal_system_get_millisecond();

            /* P46 long-pressed mid-game → break to battle-ready */
            if (s_btl_stage == 2) {
                break;
            }

            /* 0a. Strip length mode (game pauses) */
            if (s_enter_strip_len_mode) {
                __strip_length_mode();
                last_bullet_ms = last_fall_ms = last_spawn_ms =
                    last_render_ms = last_display_ms = tal_system_get_millisecond();
                continue;
            }
            /* 0b. Brightness mode (game pauses) */
            if (s_enter_brightness_mode) {
                __brightness_mode();
                last_bullet_ms = last_fall_ms = last_spawn_ms =
                    last_render_ms = last_display_ms = tal_system_get_millisecond();
                continue;
            }

            /* 1. Process pending shot */
            GAME_COLOR_E shot = s_pending_shot;
            if (shot != GCOLOR_NONE) {
                s_pending_shot = GCOLOR_NONE;
                __create_bullet(shot);
                __check_collisions(); /* catch bullet spawning on top of a shell */
            }

            /* 2. Move bullets */
            if (now - last_bullet_ms >= GAME_BULLET_SPEED_MS) {
                __move_bullets();
                __check_collisions();
                last_bullet_ms = now;
            }

            /* 3. Fall blocks */
            if (now - last_fall_ms >= s_game.fall_interval_ms) {
                __fall_blocks();
                __check_collisions();  /* catch block falling onto bullet */
                last_fall_ms = now;
            }

            /* 4. Spawn block */
            if (now - last_spawn_ms >= s_game.spawn_interval_ms) {
                __spawn_block();
                last_spawn_ms = now;
            }

            /* 5. Level check */
            __check_level_up();

            /* 6. Render LED strip */
            if (now - last_render_ms >= GAME_RENDER_TICK_MS) {
                __render_strip();
                last_render_ms = now;
            }

            /* 7. Update display */
            if (now - last_display_ms >= GAME_DISPLAY_TICK_MS) {
                __display_hud();
                last_display_ms = now;
            }

            tal_system_sleep(1);
        }

        /* P46 long-pressed mid-game → jump to battle-ready next iteration */
        if (s_btl_stage == 2) {
            continue;
        }

        /* Victory or game-over */
        if (s_game_won) {
            __victory_sweep();
            __wait_for_restart();
        } else {
            __game_over_sequence();
            __wait_for_restart();
        }
    }
}
