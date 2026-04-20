/**
 * @file game_shooter.h
 * @brief Color Shooter — WS2812 strip arcade game (runtime length 150–300)
 *
 *  Color blocks fall from the top of the strip. The player fires R/G/B bullets
 *  from the bottom. Matching colors eliminate the block (+score); mismatches
 *  cause the bullet to reverse and penalize the player. Three lives, combo
 *  multiplier, progressive speed scaling.
 *
 * @version 0.1
 * @date 2026-04-16
 * @copyright Copyright (c) Tuya Inc. All Rights Reserved.
 */
#ifndef __GAME_SHOOTER_H__
#define __GAME_SHOOTER_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── LED strip (runtime length s_led_count: GAME_LED_MIN..GAME_LED_MAX) ─ */
#define GAME_LED_STRIP_MAX   300     /* buffer + driver max pixel_num       */
#define GAME_LED_DEFAULT     150     /* power-on default                    */
#define GAME_LED_MIN         150
#define GAME_LED_MAX         300
#define GAME_LED_STEP        30
#define GAME_FLAME_ZONE      3       /* LED 0..2 : flame effect             */
#define GAME_FIELD_START     3       /* first playable position             */

/* ── Game rules ────────────────────────────────────────── */
#define GAME_MAX_LIVES       3
#define GAME_MAX_BLOCKS      16
#define GAME_MAX_BULLETS     4
#define GAME_SCORE_PER_HIT   10      /* base score per elimination          */
#define GAME_SCORE_PENALTY   5       /* deducted on reversed-bullet hit     */
#define GAME_LEVEL_UP_SCORE  100     /* points required per level           */
#define GAME_MAX_LEVEL       10

/* ── Timing (ms) ───────────────────────────────────────── */
#define GAME_BULLET_SPEED_MS 20      /* bullet moves 1 LED / 20 ms         */
#define GAME_FLAME_TICK_MS   80      /* flame animation refresh             */
#define GAME_RENDER_TICK_MS  15      /* LED strip refresh interval          */
#define GAME_DISPLAY_TICK_MS 300     /* LCD HUD refresh interval            */

/* ── Single-player health system ──────────────────────── */
#define GAME_HEALTH_INIT     3       /* starting HealthCount (green LEDs)   */
#define GAME_HEALTH_COMBO    3       /* consecutive hits needed for +1 HP   */

/* ── Battle mode ───────────────────────────────────────── */
#define GAME_BATTLE_AMMO        20   /* shots per player                    */
#define GAME_BATTLE_OBSTACLES   20   /* obstacles per side                  */

/* ── Speed table (per level) ───────────────────────────── */
#define GAME_SPAWN_BASE_MS   2000
#define GAME_SPAWN_MIN_MS    800
#define GAME_FALL_BASE_MS    400
#define GAME_FALL_MIN_MS     200

/* ── Pixel driver ──────────────────────────────────────── */
#define GAME_COLOR_RES       1000    /* pixel_resolution for WS2812 driver  */

/* ── Display (optional, set to 1 to enable) ────────────── */
#ifndef GAME_USE_DISPLAY
#define GAME_USE_DISPLAY     0
#endif

#ifndef GAME_DISPLAY_NAME
#define GAME_DISPLAY_NAME    "display"
#endif

/**
 * @brief Run the Color Shooter game (blocks forever).
 *        Call after board_register_hardware().
 */
void game_shooter_run(void);

#ifdef __cplusplus
}
#endif

#endif /* __GAME_SHOOTER_H__ */
