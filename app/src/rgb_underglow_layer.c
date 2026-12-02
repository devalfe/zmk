/*
 * Copyright (c) 2025 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/device.h>
#include <zephyr/sys/util.h>

#include <zmk/rgb_underglow_layer.h>

#define DT_DRV_COMPAT zmk_underglow_layers

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

#define ZMK_LAYER_ID(node) DT_PROP(node, layer_id),

static const uint8_t layer_ids[] = {DT_FOREACH_CHILD_STATUS_OKAY(DT_DRV_INST(0), ZMK_LAYER_ID)};

#define ZMK_HOT_KEY_ENTRY(idx, node) DT_PROP_BY_IDX(node, hot_keys, idx),

#define ZMK_HOT_KEYS(node)                                                                         \
    COND_CODE_1(DT_NODE_HAS_PROP(node, hot_keys),                                                  \
                (LISTIFY(DT_PROP_LEN(node, hot_keys), ZMK_HOT_KEY_ENTRY, (), node) 0xFF), (0xFF))

#define ZMK_LAYER_COLORS(node)                                                                     \
    {                                                                                              \
        .base =                                                                                    \
            {                                                                                      \
                .h = DT_PROP_BY_IDX(node, base, 0),                                                \
                .s = DT_PROP_BY_IDX(node, base, 1),                                                \
                .b = DT_PROP_BY_IDX(node, base, 2),                                                \
            },                                                                                     \
        .hot =                                                                                     \
            {                                                                                      \
                .h = COND_CODE_1(DT_NODE_HAS_PROP(node, hot), (DT_PROP_BY_IDX(node, hot, 0)),      \
                                 (0)),                                                             \
                .s = COND_CODE_1(DT_NODE_HAS_PROP(node, hot), (DT_PROP_BY_IDX(node, hot, 1)),      \
                                 (0)),                                                             \
                .b = COND_CODE_1(DT_NODE_HAS_PROP(node, hot), (DT_PROP_BY_IDX(node, hot, 2)),      \
                                 (0)),                                                             \
            },                                                                                     \
        .hot_keys = {ZMK_HOT_KEYS(node)},                                                          \
    },

static const struct zmk_underglow_layer_colors
    layer_colors[] = {DT_FOREACH_CHILD_STATUS_OKAY(DT_DRV_INST(0), ZMK_LAYER_COLORS)};

bool rgb_underglow_layer_available(void) { return true; }

const struct zmk_underglow_layer_colors *rgb_underglow_layer_get(uint8_t layer) {
    for (size_t i = 0; i < ARRAY_SIZE(layer_colors); i++) {
        if (layer_ids[i] == layer) {
            return &layer_colors[i];
        }
    }
    return NULL;
}

#else

bool rgb_underglow_layer_available(void) { return false; }

const struct zmk_underglow_layer_colors *rgb_underglow_layer_get(uint8_t layer) { return NULL; }

#endif /* DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) */
