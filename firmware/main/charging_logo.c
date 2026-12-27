// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "charging_logo.h"
#include <math.h>
#include <string.h>

/* The slashes of splash_wave.c, larger. */
#define SLASH_X 15.25f // bottom centre of the first one
#define SLASH_PITCH 36.5f
#define SLASH_LEAN 36.5f
#define SLASH_HALF_WIDTH 14.5f

static float clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }

void charging_logo_render(uint16_t *px, float level, float glow) {
  static const float empty[3] = {41, 41, 41}, orange[3] = {255, 98, 31},
                     light[3] = {255, 235, 215};
  memset(px, 0, CHARGING_LOGO_W * CHARGING_LOGO_H * sizeof(*px));
  for (int y = 0; y < CHARGING_LOGO_H; y++) {
    float up = 1 - (y + 0.5f) / CHARGING_LOGO_H;
    for (int i = 0; i < 3; i++) {
      float fill =
          clamp01((clamp01(level * 3 - i) - up) * CHARGING_LOGO_H + 0.5f);
      float shine = 0;
      if (glow >= 0) { // starts and ends out of sight
        float d = (i + up) / 3 / fmaxf(level, 0.01f) - (glow * 1.7f - 0.35f);
        shine = 0.55f * expf(-d * d / (0.13f * 0.13f));
      }
      float rgb[3];
      for (int c = 0; c < 3; c++) {
        float lit = orange[c] + (light[c] - orange[c]) * shine;
        rgb[c] = (empty[c] + (lit - empty[c]) * fill) / 255;
      }
      float mid = SLASH_X + i * SLASH_PITCH + SLASH_LEAN * up;
      float l = mid - SLASH_HALF_WIDTH, r = mid + SLASH_HALF_WIDTH;
      for (int x = (int)l; x < r; x++) {
        float a = fminf(r, x + 1) - fmaxf(l, x); // smooth edges
        px[y * CHARGING_LOGO_W + x] = (int)(rgb[0] * 31 * a + 0.5f) << 11 |
                                      (int)(rgb[1] * 63 * a + 0.5f) << 5 |
                                      (int)(rgb[2] * 31 * a + 0.5f);
      }
    }
  }
}
