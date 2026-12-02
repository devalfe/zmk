/*
 * Copyright (c) 2025 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <zmk/matrix.h>
#include <zmk/rgb_underglow.h>

struct zmk_underglow_layer_colors {
    struct zmk_led_hsb base;
    struct zmk_led_hsb hot;
    // Positions highlighted in `hot`, terminated by 0xFF (position values are
    // always < ZMK_KEYMAP_LEN, so 0xFF is a safe sentinel).
    uint8_t hot_keys[ZMK_KEYMAP_LEN + 1];
};

bool rgb_underglow_layer_available(void);
const struct zmk_underglow_layer_colors *rgb_underglow_layer_get(uint8_t layer);
