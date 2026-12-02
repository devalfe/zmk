/*
 * Copyright (c) 2025 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zmk/split/peripheral_layers.h>

static uint8_t peripheral_active_layer = 0;

void peripheral_layers_set(uint8_t layer) { peripheral_active_layer = layer; }

uint8_t peripheral_highest_layer_active(void) { return peripheral_active_layer; }
