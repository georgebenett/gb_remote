// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
/* The logo's three slashes as a battery gauge: they fill one after the other.
 * Pure drawing, no LVGL, so test/ can run it. */
#pragma once
#include <stdint.h>

#define CHARGING_LOGO_W 140
#define CHARGING_LOGO_H 112

/** Draw as RGB565. `level` 0..1; `glow` 0..1 is how far the light has run up
 * the filled part, negative for none. */
void charging_logo_render(uint16_t *px, float level, float glow);
