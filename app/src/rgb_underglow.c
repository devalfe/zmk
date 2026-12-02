/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>

#include <math.h>
#include <stdlib.h>

#include <zephyr/logging/log.h>

#include <zephyr/drivers/led_strip.h>
#include <drivers/ext_power.h>

#include <zmk/rgb_underglow.h>

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_LAYER)
#include <zmk/rgb_underglow_layer.h>
#include <zmk/keymap.h>
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/split/peripheral_layers.h>
#endif
#endif

#include <zmk/activity.h>
#include <zmk/usb.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/workqueue.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if !DT_HAS_CHOSEN(zmk_underglow)

#error "A zmk,underglow chosen node must be declared"

#endif

#define STRIP_CHOSEN DT_CHOSEN(zmk_underglow)
#define STRIP_NUM_PIXELS DT_PROP(STRIP_CHOSEN, chain_length)

#define HUE_MAX 360
#define SAT_MAX 100
#define BRT_MAX 100

BUILD_ASSERT(CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN <= CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX,
             "ERROR: RGB underglow maximum brightness is less than minimum brightness");

enum rgb_underglow_effect {
    UNDERGLOW_EFFECT_SOLID,
    UNDERGLOW_EFFECT_BREATHE,
    UNDERGLOW_EFFECT_SPECTRUM,
    UNDERGLOW_EFFECT_SWIRL,
    UNDERGLOW_EFFECT_WAVE,
    UNDERGLOW_EFFECT_DIAGONAL,
    UNDERGLOW_EFFECT_PERKEY,
    UNDERGLOW_EFFECT_RAIN,
    UNDERGLOW_EFFECT_STARLIGHT,
    UNDERGLOW_EFFECT_SPLASH,
    UNDERGLOW_EFFECT_HEATMAP,
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_LAYER)
    UNDERGLOW_EFFECT_LAYER,
#endif
    UNDERGLOW_EFFECT_NUMBER // Used to track number of underglow effects
};

struct rgb_underglow_state {
    struct zmk_led_hsb color;
    uint8_t animation_speed;
    uint8_t current_effect;
    uint16_t animation_step;
    bool on;
};

static const struct device *led_strip;

static struct led_rgb pixels[STRIP_NUM_PIXELS];

static struct rgb_underglow_state state;

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
static const struct device *const ext_power = DEVICE_DT_GET(DT_INST(0, zmk_ext_power_generic));
#endif

static struct zmk_led_hsb hsb_scale_min_max(struct zmk_led_hsb hsb) {
    hsb.b = CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN +
            (CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX - CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN) * hsb.b / BRT_MAX;
    return hsb;
}

static struct zmk_led_hsb hsb_scale_zero_max(struct zmk_led_hsb hsb) {
    hsb.b = hsb.b * CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX / BRT_MAX;
    return hsb;
}

static struct led_rgb hsb_to_rgb(struct zmk_led_hsb hsb) {
    float r = 0, g = 0, b = 0;

    uint8_t i = hsb.h / 60;
    float v = hsb.b / ((float)BRT_MAX);
    float s = hsb.s / ((float)SAT_MAX);
    float f = hsb.h / ((float)HUE_MAX) * 6 - i;
    float p = v * (1 - s);
    float q = v * (1 - f * s);
    float t = v * (1 - (1 - f) * s);

    switch (i % 6) {
    case 0:
        r = v;
        g = t;
        b = p;
        break;
    case 1:
        r = q;
        g = v;
        b = p;
        break;
    case 2:
        r = p;
        g = v;
        b = t;
        break;
    case 3:
        r = p;
        g = q;
        b = v;
        break;
    case 4:
        r = t;
        g = p;
        b = v;
        break;
    case 5:
        r = v;
        g = p;
        b = q;
        break;
    }

    struct led_rgb rgb = {r : r * 255, g : g * 255, b : b * 255};

    return rgb;
}

static void zmk_rgb_underglow_effect_solid(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(state.color));
    }
}

static void zmk_rgb_underglow_effect_breathe(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.b = abs(state.animation_step - 1200) / 12;

        pixels[i] = hsb_to_rgb(hsb_scale_zero_max(hsb));
    }

    state.animation_step += state.animation_speed * 10;

    if (state.animation_step > 2400) {
        state.animation_step = 0;
    }
}

static void zmk_rgb_underglow_effect_spectrum(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.h = state.animation_step;

        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step += state.animation_speed;
    state.animation_step = state.animation_step % HUE_MAX;
}

static void zmk_rgb_underglow_effect_swirl(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.h = (HUE_MAX / STRIP_NUM_PIXELS * i + state.animation_step) % HUE_MAX;

        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step += state.animation_speed * 2;
    state.animation_step = state.animation_step % HUE_MAX;
}

// WAVE: rainbow anchored at each half's inner-edge keys (chain start), flowing
// outward to the outer edges, mirrored between halves, with a soft brightness ripple.
// Phase runs in half-degree units at 25 ms ticks for smoother motion.
static void zmk_rgb_underglow_effect_wave(void) {
    uint16_t total = CONFIG_ZMK_RGB_UNDERGLOW_CHAIN_TOTAL > 0 ? CONFIG_ZMK_RGB_UNDERGLOW_CHAIN_TOTAL
                                                             : STRIP_NUM_PIXELS;
    uint16_t phase = (HUE_MAX * 2 - state.animation_step % (HUE_MAX * 2)) % (HUE_MAX * 2);
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        uint16_t g = i + CONFIG_ZMK_RGB_UNDERGLOW_CHAIN_OFFSET;
        hsb.h = (((uint32_t)HUE_MAX * 2 * g / total + phase) % (HUE_MAX * 2)) / 2;
        hsb.b = hsb.b * (60 + 40 * (0.5f + 0.5f * sinf((float)g * 0.6f - (float)state.animation_step * 0.025f))) / 100;
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step += state.animation_speed;
    state.animation_step = state.animation_step % (HUE_MAX * 2);
}

// DIAGONAL: chevron rainbow born at the inner-edge keys and flowing outward,
// with a traveling light crest. Per-LED row/col come from the per-half
// zmk,underglow-led-coords node; without it the effect stays inert.
#if defined(DT_N_NODELABEL_underglow_led_coords)
#define DIAG_COORDS DT_NODELABEL(underglow_led_coords)
static const uint8_t diag_rows[] = DT_PROP(DIAG_COORDS, led_row);
static const uint8_t diag_cols[] = DT_PROP(DIAG_COORDS, led_col);
#endif

static void zmk_rgb_underglow_effect_diagonal(void) {
#if defined(DT_N_NODELABEL_underglow_led_coords)
    uint16_t step = state.animation_step % (HUE_MAX * 2);
    uint16_t phase = (HUE_MAX * 2 - step) % (HUE_MAX * 2);
    float crest_at = (float)step / (float)(HUE_MAX * 2) * 9.0f;
    for (int i = 0; i < STRIP_NUM_PIXELS && i < DT_PROP_LEN(DIAG_COORDS, led_row); i++) {
        struct zmk_led_hsb hsb = state.color;
        uint8_t d = diag_rows[i] + diag_cols[i]; // diagonal coordinate, 0..8
        hsb.h = (((uint32_t)HUE_MAX * 2 * d / 9 + phase) % (HUE_MAX * 2)) / 2;
        float x = fabsf((float)d - crest_at);
        if (x > 4.5f) {
            x = 9.0f - x;
        }
        float crest = x >= 1.0f ? 0.0f : (1.0f - x) / 1.0f;
        hsb.b = hsb.b * (85 + 15 * crest) / 100;
        hsb.s = hsb.s * (1.0f - 0.3f * crest);
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }
#endif

    state.animation_step += state.animation_speed * 2;
    state.animation_step = state.animation_step % (HUE_MAX * 2);
}

// PER-KEY (QMK "pixel_flow" style): every LED keeps its own random hue while a
// brightness pulse travels along the LED chain, so each key reads on its own and
// the flow moves through the keyboard instead of grouping.
static const uint16_t perkey_perm[STRIP_NUM_PIXELS] = {
    255, 153, 341, 32, 204, 118, 325, 51, 274, 188, 239,
    67,  0,   137, 290, 169, 306, 102, 16, 83,  220,
};

static void zmk_rgb_underglow_effect_perkey(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        uint16_t base = (uint16_t)((perkey_perm[i] * 2) % (HUE_MAX * 2));
        uint16_t wave = (uint16_t)((state.animation_step + i * 24) % (HUE_MAX * 2));
        float pulse = 0.5f + 0.5f * sinf(wave * 0.0436f);
        hsb.h = (uint16_t)(((base + state.animation_step / 4) % (HUE_MAX * 2)) / 2);
        hsb.b = hsb.b * (25 + 75 * pulse) / 100;
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step += state.animation_speed;
    state.animation_step = state.animation_step % (HUE_MAX * 2);
}

// ---------------------------------------------------------------------------
// Per-key effect family (QMK-inspired): RAIN, STARLIGHT, SPLASH, HEATMAP
// ---------------------------------------------------------------------------
#if defined(DT_N_NODELABEL_underglow_led_coords)
#define LED_COORDS_NODE DT_NODELABEL(underglow_led_coords)
static const uint8_t led_rows[] = DT_PROP(LED_COORDS_NODE, led_row);
static const uint8_t led_cols[] = DT_PROP(LED_COORDS_NODE, led_col);
static const uint8_t led_of_pos[] = DT_PROP(LED_COORDS_NODE, led_index);
#endif

static uint32_t zmk_rgb_hash(uint32_t x) {
    x ^= x >> 16;
    x *= 2246822519u;
    x ^= x >> 13;
    x *= 3266489917u;
    x ^= x >> 16;
    return x;
}

// RAIN: every LED holds a random hue that is re-rolled about once a second,
// so the board keeps reshuffling like falling confetti.
static uint16_t rain_hue[STRIP_NUM_PIXELS];
static uint32_t rain_roll = 0;

static void zmk_rgb_underglow_effect_rain(void) {
    // Avanzamos el contador global cada frame
    rain_roll++;
    
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        // 1. MAGIA: Multiplicamos 'i' por un primo gigante (2654435761u) 
        // Esto separa los números de las teclas vecinas de forma radical.
        // Así el hash devuelve resultados totalmente no correlacionados.
        uint32_t h = zmk_rgb_hash((uint32_t)i * 2654435761u + rain_roll);
        
        // 2. Probabilidad de cambio (h % 30 == 0 significa 1 posibilidad entre 30 por frame)
        // Si quieres que cambien más rápido, baja el 30 a 15. Si lo quieres más lento, súbelo a 60.
        if (rain_roll == 1 || (h % 30 == 0)) {
            // 3. Asignamos el nuevo tono (Hue), eligiendo el mas alejado del resto
            //    para que dos teclas no caigan casi en el mismo color (manchas).
            uint16_t best = (uint16_t)(zmk_rgb_hash(h) % 360);
            uint16_t best_gap = 0;
            for (int tries = 0; tries < 12; tries++) {
                uint16_t cand = (uint16_t)(zmk_rgb_hash(h + tries * 7919u) % 360);
                uint16_t gap = 360;
                for (int j = 0; j < STRIP_NUM_PIXELS; j++) {
                    if (j == i) {
                        continue;
                    }
                    int d = abs((int)cand - (int)rain_hue[j]);
                    if (d > 180) {
                        d = 360 - d;
                    }
                    if (d < gap) {
                        gap = (uint16_t)d;
                    }
                }
                if (gap > best_gap) {
                    best_gap = gap;
                    best = cand;
                }
            }
            rain_hue[i] = best;
        }

        struct zmk_led_hsb hsb = state.color;
        hsb.h = rain_hue[i];
        
        // 4. Mantenemos el efecto de respiración/onda
        float shimmer = 0.5f + 0.5f * sinf((float)i * 0.7f + (float)state.animation_step * 0.02f);
        hsb.b = hsb.b * (55 + 45 * shimmer) / 100;
        
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }
    
    // 5. Avanzar la animación global
    state.animation_step += state.animation_speed;
    state.animation_step = state.animation_step % (HUE_MAX * 2);
}
// STARLIGHT: every LED twinkles on its own phase, hue and rate.
static void zmk_rgb_underglow_effect_starlight(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        uint32_t h = zmk_rgb_hash((uint32_t)(i + 1) * 2654435761u);
        struct zmk_led_hsb hsb = state.color;
        hsb.h = (uint16_t)((h >> 16) % 360);
        float phase = (float)(h % 360) * 0.01745f;
        float rate = 0.4f + (float)((h >> 8) % 30) * 0.05f;
        float tw = 0.5f + 0.5f * sinf(phase + (float)state.animation_step * rate * 0.1f);
        tw = tw * tw;
        hsb.b = hsb.b * (uint8_t)(tw * 100) / 100;
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step += state.animation_speed;
    state.animation_step = state.animation_step % (HUE_MAX * 2);
}

// SPLASH: a ring of light expands from the key you press and fades out.
static int8_t splash_led = -1;
static uint16_t splash_step = 0;

static void zmk_rgb_underglow_effect_splash(void) {
#if defined(DT_N_NODELABEL_underglow_led_coords)
    if (splash_led >= 0) {
        float radius = (float)splash_step * 0.35f;
        for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
            struct zmk_led_hsb hsb = state.color;
            float d = (float)(abs((int)led_rows[i] - (int)led_rows[splash_led]) +
                              abs((int)led_cols[i] - (int)led_cols[splash_led]));
            float ring = 1.0f - fabsf(d - radius) / 1.6f;
            if (ring < 0.0f) {
                ring = 0.0f;
            }
            float fade = 1.0f - (float)splash_step / 120.0f;
            if (fade < 0.0f) {
                fade = 0.0f;
            }
            hsb.b = hsb.b * (uint8_t)(ring * ring * fade * 100) / 100;
            pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
        }
        splash_step++;
        if (splash_step > 120) {
            splash_led = -1;
        }
    } else {
        for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
            pixels[i] = (struct led_rgb){0, 0, 0};
        }
    }
#else
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = (struct led_rgb){0, 0, 0};
    }
#endif

    state.animation_step += state.animation_speed;
    state.animation_step = state.animation_step % (HUE_MAX * 2);
}

// HEATMAP: keys you type heat up and the heat spreads to their neighbours.
static uint8_t heat[STRIP_NUM_PIXELS];

static void zmk_rgb_underglow_effect_heatmap(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        if (heat[i] > 3) {
            heat[i] -= 3;
        } else {
            heat[i] = 0;
        }
        hsb.h = (uint16_t)((uint16_t)heat[i] * 60u / 255u);
        hsb.b = hsb.b * heat[i] / 100;
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step += state.animation_speed;
    state.animation_step = state.animation_step % (HUE_MAX * 2);
}

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_LAYER)

// LAYER: static per-layer color map (base + hot keys), recolored on layer change.
// Repaints every tick so entering the effect and RGB_BRI/RGB_SAT show immediately.
static uint8_t flash[STRIP_NUM_PIXELS];

static struct led_rgb layer_flash_blend(struct led_rgb base, uint8_t f) {
    struct led_rgb out;
    out.r = (uint8_t)(base.r + ((uint16_t)(255 - base.r) * f) / 255);
    out.g = (uint8_t)(base.g + ((uint16_t)(255 - base.g) * f) / 255);
    out.b = (uint8_t)(base.b + ((uint16_t)(255 - base.b) * f) / 255);
    return out;
}

static bool layer_pos_is_hot(const struct zmk_underglow_layer_colors *colors, uint8_t pos) {
    for (size_t k = 0; k < ARRAY_SIZE(colors->hot_keys); k++) {
        if (colors->hot_keys[k] == 0xFF) {
            break;
        }
        if (colors->hot_keys[k] == pos) {
            return true;
        }
    }
    return false;
}

static struct led_rgb layer_hsb_to_rgb(struct zmk_led_hsb c) {
    struct zmk_led_hsb hsb = {
        .h = c.h,
        .s = (uint8_t)(((uint16_t)c.s * state.color.s) / 100),
        .b = (uint8_t)(((uint16_t)c.b * state.color.b) / 100),
    };
    return hsb_to_rgb(hsb_scale_min_max(hsb));
}

static void zmk_rgb_underglow_effect_layer(void) {
#if defined(DT_N_NODELABEL_underglow_led_coords)
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    uint8_t layer = peripheral_highest_layer_active();
#else
    uint8_t layer = zmk_keymap_layer_index_to_id(zmk_keymap_highest_layer_active());
#endif

    const struct zmk_underglow_layer_colors *colors = rgb_underglow_layer_get(layer);
    if (colors == NULL) {
        colors = rgb_underglow_layer_get(0);
    }

    struct led_rgb off = {0, 0, 0};
    struct led_rgb base_rgb = off;
    if (colors != NULL) {
        base_rgb = layer_hsb_to_rgb(colors->base);
    }

    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = base_rgb;
    }

    if (colors != NULL) {
        struct led_rgb hot_rgb = layer_hsb_to_rgb(colors->hot);
        for (int p = 0; p < ARRAY_SIZE(led_of_pos); p++) {
            uint8_t led = led_of_pos[p];
            if (led >= STRIP_NUM_PIXELS) {
                continue;
            }
            if (layer_pos_is_hot(colors, (uint8_t)p)) {
                pixels[led] = hot_rgb;
            }
        }
    }

    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        if (flash[i] > 0) {
            pixels[i] = layer_flash_blend(pixels[i], flash[i]);
            flash[i] = (flash[i] > 42) ? (uint8_t)(flash[i] - 42) : 0;
        }
    }
#else
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = (struct led_rgb){0, 0, 0};
    }
#endif
}

#endif // IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_LAYER)

#if defined(DT_N_NODELABEL_underglow_led_coords)
static int zmk_rgb_perkey_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev == NULL || !ev->state || ev->position >= ARRAY_SIZE(led_of_pos)) {
        return 0;
    }

    uint8_t led = led_of_pos[ev->position];
    if (led >= STRIP_NUM_PIXELS) {
        return 0;
    }

    if (state.current_effect == UNDERGLOW_EFFECT_SPLASH) {
        splash_led = led;
        splash_step = 0;
    } else if (state.current_effect == UNDERGLOW_EFFECT_HEATMAP) {
        heat[led] = 255;
        for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
            uint8_t d = (uint8_t)(abs((int)led_rows[i] - (int)led_rows[led]) +
                                   abs((int)led_cols[i] - (int)led_cols[led]));
            if (d == 1 && heat[i] < 175) {
                heat[i] += 80;
            }
        }
    }
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_LAYER)
    else if (state.current_effect == UNDERGLOW_EFFECT_LAYER) {
        flash[led] = 255;
    }
#endif

    return 0;
}

ZMK_LISTENER(zmk_rgb_perkey, zmk_rgb_perkey_listener);
ZMK_SUBSCRIPTION(zmk_rgb_perkey, zmk_position_state_changed);
#endif

static uint8_t tick_half = 0;

static void zmk_rgb_underglow_tick(struct k_work *work) {
    if (state.current_effect != UNDERGLOW_EFFECT_WAVE && state.current_effect != UNDERGLOW_EFFECT_DIAGONAL &&
        state.current_effect != UNDERGLOW_EFFECT_PERKEY && state.current_effect != UNDERGLOW_EFFECT_RAIN &&
        state.current_effect != UNDERGLOW_EFFECT_STARLIGHT && state.current_effect != UNDERGLOW_EFFECT_SPLASH &&
        state.current_effect != UNDERGLOW_EFFECT_HEATMAP) {
        tick_half ^= 1;
        if (!tick_half) {
            return; // native effects keep their original 50 ms cadence
        }
    }

    switch (state.current_effect) {
    case UNDERGLOW_EFFECT_SOLID:
        zmk_rgb_underglow_effect_solid();
        break;
    case UNDERGLOW_EFFECT_BREATHE:
        zmk_rgb_underglow_effect_breathe();
        break;
    case UNDERGLOW_EFFECT_SPECTRUM:
        zmk_rgb_underglow_effect_spectrum();
        break;
    case UNDERGLOW_EFFECT_SWIRL:
        zmk_rgb_underglow_effect_swirl();
        break;
    case UNDERGLOW_EFFECT_WAVE:
        zmk_rgb_underglow_effect_wave();
        break;
    case UNDERGLOW_EFFECT_DIAGONAL:
        zmk_rgb_underglow_effect_diagonal();
        break;
    case UNDERGLOW_EFFECT_PERKEY:
        zmk_rgb_underglow_effect_perkey();
        break;
    case UNDERGLOW_EFFECT_RAIN:
        zmk_rgb_underglow_effect_rain();
        break;
    case UNDERGLOW_EFFECT_STARLIGHT:
        zmk_rgb_underglow_effect_starlight();
        break;
    case UNDERGLOW_EFFECT_SPLASH:
        zmk_rgb_underglow_effect_splash();
        break;
    case UNDERGLOW_EFFECT_HEATMAP:
        zmk_rgb_underglow_effect_heatmap();
        break;
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_LAYER)
    case UNDERGLOW_EFFECT_LAYER:
        zmk_rgb_underglow_effect_layer();
        break;
#endif
    }

    int err = led_strip_update_rgb(led_strip, pixels, STRIP_NUM_PIXELS);
    if (err < 0) {
        LOG_ERR("Failed to update the RGB strip (%d)", err);
    }
}

K_WORK_DEFINE(underglow_tick_work, zmk_rgb_underglow_tick);

static void zmk_rgb_underglow_tick_handler(struct k_timer *timer) {
    if (!state.on) {
        return;
    }

    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &underglow_tick_work);
}

K_TIMER_DEFINE(underglow_tick, zmk_rgb_underglow_tick_handler, NULL);

#if IS_ENABLED(CONFIG_SETTINGS)
static int rgb_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    const char *next;
    int rc;

    if (settings_name_steq(name, "state", &next) && !next) {
        if (len != sizeof(state)) {
            return -EINVAL;
        }

        rc = read_cb(cb_arg, &state, sizeof(state));
        if (rc >= 0) {
            if (state.on) {
                k_timer_start(&underglow_tick, K_NO_WAIT, K_MSEC(25));
            }

            return 0;
        }

        return rc;
    }

    return -ENOENT;
}

SETTINGS_STATIC_HANDLER_DEFINE(rgb_underglow, "rgb/underglow", NULL, rgb_settings_set, NULL, NULL);

static void zmk_rgb_underglow_save_state_work(struct k_work *_work) {
    settings_save_one("rgb/underglow/state", &state, sizeof(state));
}

static struct k_work_delayable underglow_save_work;
#endif

static int zmk_rgb_underglow_init(void) {
    led_strip = DEVICE_DT_GET(STRIP_CHOSEN);

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
    if (!device_is_ready(ext_power)) {
        LOG_ERR("External power device \"%s\" is not ready", ext_power->name);
        return -ENODEV;
    }
#endif

    state = (struct rgb_underglow_state){
        color : {
            h : CONFIG_ZMK_RGB_UNDERGLOW_HUE_START,
            s : CONFIG_ZMK_RGB_UNDERGLOW_SAT_START,
            b : CONFIG_ZMK_RGB_UNDERGLOW_BRT_START,
        },
        animation_speed : CONFIG_ZMK_RGB_UNDERGLOW_SPD_START,
        current_effect : CONFIG_ZMK_RGB_UNDERGLOW_EFF_START,
        animation_step : 0,
        on : IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_ON_START)
    };

    if (state.current_effect >= UNDERGLOW_EFFECT_NUMBER) {
        state.current_effect = UNDERGLOW_EFFECT_NUMBER - 1;
    }

#if IS_ENABLED(CONFIG_SETTINGS)
    k_work_init_delayable(&underglow_save_work, zmk_rgb_underglow_save_state_work);
#endif

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
    state.on = zmk_usb_is_powered();
#endif

    if (state.on) {
        k_timer_start(&underglow_tick, K_NO_WAIT, K_MSEC(25));
    }

    return 0;
}

int zmk_rgb_underglow_save_state(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    int ret = k_work_reschedule(&underglow_save_work, K_MSEC(CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE));
    return MIN(ret, 0);
#else
    return 0;
#endif
}

int zmk_rgb_underglow_get_state(bool *on_off) {
    if (!led_strip)
        return -ENODEV;

    *on_off = state.on;
    return 0;
}

int zmk_rgb_underglow_on(void) {
    if (!led_strip)
        return -ENODEV;

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
    if (ext_power != NULL) {
        int rc = ext_power_enable(ext_power);
        if (rc != 0) {
            LOG_ERR("Unable to enable EXT_POWER: %d", rc);
        }
    }
#endif

    state.on = true;
    state.animation_step = 0;
    k_timer_start(&underglow_tick, K_NO_WAIT, K_MSEC(25));

    return zmk_rgb_underglow_save_state();
}

static void zmk_rgb_underglow_off_handler(struct k_work *work) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = (struct led_rgb){r : 0, g : 0, b : 0};
    }

    led_strip_update_rgb(led_strip, pixels, STRIP_NUM_PIXELS);
}

K_WORK_DEFINE(underglow_off_work, zmk_rgb_underglow_off_handler);

int zmk_rgb_underglow_off(void) {
    if (!led_strip)
        return -ENODEV;

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
    if (ext_power != NULL) {
        int rc = ext_power_disable(ext_power);
        if (rc != 0) {
            LOG_ERR("Unable to disable EXT_POWER: %d", rc);
        }
    }
#endif

    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &underglow_off_work);

    k_timer_stop(&underglow_tick);
    state.on = false;

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_calc_effect(int direction) {
    return (state.current_effect + UNDERGLOW_EFFECT_NUMBER + direction) % UNDERGLOW_EFFECT_NUMBER;
}

int zmk_rgb_underglow_select_effect(int effect) {
    if (!led_strip)
        return -ENODEV;

    if (effect < 0 || effect >= UNDERGLOW_EFFECT_NUMBER) {
        return -EINVAL;
    }

    state.current_effect = effect;
    state.animation_step = 0;

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_cycle_effect(int direction) {
    return zmk_rgb_underglow_select_effect(zmk_rgb_underglow_calc_effect(direction));
}

int zmk_rgb_underglow_toggle(void) {
    return state.on ? zmk_rgb_underglow_off() : zmk_rgb_underglow_on();
}

int zmk_rgb_underglow_set_hsb(struct zmk_led_hsb color) {
    if (color.h > HUE_MAX || color.s > SAT_MAX || color.b > BRT_MAX) {
        return -ENOTSUP;
    }

    state.color = color;

    return 0;
}

struct zmk_led_hsb zmk_rgb_underglow_calc_hue(int direction) {
    struct zmk_led_hsb color = state.color;

    color.h += HUE_MAX + (direction * CONFIG_ZMK_RGB_UNDERGLOW_HUE_STEP);
    color.h %= HUE_MAX;

    return color;
}

struct zmk_led_hsb zmk_rgb_underglow_calc_sat(int direction) {
    struct zmk_led_hsb color = state.color;

    int s = color.s + (direction * CONFIG_ZMK_RGB_UNDERGLOW_SAT_STEP);
    if (s < 0) {
        s = 0;
    } else if (s > SAT_MAX) {
        s = SAT_MAX;
    }
    color.s = s;

    return color;
}

struct zmk_led_hsb zmk_rgb_underglow_calc_brt(int direction) {
    struct zmk_led_hsb color = state.color;

    int b = color.b + (direction * CONFIG_ZMK_RGB_UNDERGLOW_BRT_STEP);
    color.b = CLAMP(b, 0, BRT_MAX);

    return color;
}

int zmk_rgb_underglow_change_hue(int direction) {
    if (!led_strip)
        return -ENODEV;

    state.color = zmk_rgb_underglow_calc_hue(direction);

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_change_sat(int direction) {
    if (!led_strip)
        return -ENODEV;

    state.color = zmk_rgb_underglow_calc_sat(direction);

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_change_brt(int direction) {
    if (!led_strip)
        return -ENODEV;

    state.color = zmk_rgb_underglow_calc_brt(direction);

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_change_spd(int direction) {
    if (!led_strip)
        return -ENODEV;

    if (state.animation_speed == 1 && direction < 0) {
        return 0;
    }

    state.animation_speed += direction;

    if (state.animation_speed > 5) {
        state.animation_speed = 5;
    }

    return zmk_rgb_underglow_save_state();
}

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE) ||                                          \
    IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
struct rgb_underglow_sleep_state {
    bool is_awake;
    bool rgb_state_before_sleeping;
};

static int rgb_underglow_auto_state(bool target_wake_state) {
    static struct rgb_underglow_sleep_state sleep_state = {
        is_awake : true,
        rgb_state_before_sleeping : false
    };

    // wake up event while awake, or sleep event while sleeping -> no-op
    if (target_wake_state == sleep_state.is_awake) {
        return 0;
    }
    sleep_state.is_awake = target_wake_state;

    if (sleep_state.is_awake) {
        if (sleep_state.rgb_state_before_sleeping) {
            return zmk_rgb_underglow_on();
        } else {
            return zmk_rgb_underglow_off();
        }
    } else {
        sleep_state.rgb_state_before_sleeping = state.on;
        return zmk_rgb_underglow_off();
    }
}

static int rgb_underglow_event_listener(const zmk_event_t *eh) {

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE)
    if (as_zmk_activity_state_changed(eh)) {
        return rgb_underglow_auto_state(zmk_activity_get_state() == ZMK_ACTIVITY_ACTIVE);
    }
#endif

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
    if (as_zmk_usb_conn_state_changed(eh)) {
        return rgb_underglow_auto_state(zmk_usb_is_powered());
    }
#endif

    return -ENOTSUP;
}

ZMK_LISTENER(rgb_underglow, rgb_underglow_event_listener);
#endif // IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE) ||
       // IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE)
ZMK_SUBSCRIPTION(rgb_underglow, zmk_activity_state_changed);
#endif

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
ZMK_SUBSCRIPTION(rgb_underglow, zmk_usb_conn_state_changed);
#endif

SYS_INIT(zmk_rgb_underglow_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
