/*
 * Copyright (c) 2025 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>

// Stores the active layer resolved on the central and broadcast to this
// peripheral over the split transport. Returns 0 (default layer) until a layer
// update arrives.
void peripheral_layers_set(uint8_t layer);

uint8_t peripheral_highest_layer_active(void);
