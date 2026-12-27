// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
/* Host test for the charging screen's logo. */
#include "../main/charging_logo.h"
#include <assert.h>
#include <stdio.h>

static uint16_t px[CHARGING_LOGO_W * CHARGING_LOGO_H];

static int orange(void) {
  int n = 0;
  for (int i = 0; i < CHARGING_LOGO_W * CHARGING_LOGO_H; i++)
    n += px[i] >> 11 > 20;
  return n;
}

int main(void) {
  /* Every frame stays in bounds (the sanitizers check). */
  for (int l = 0; l <= 100; l++)
    for (int g = -10; g <= 100; g += 10)
      charging_logo_render(px, l / 100.0f, g / 100.0f);

  charging_logo_render(px, 0, -1);
  assert(orange() == 0);
  charging_logo_render(px, 1, -1);
  int full = orange(), last = 0;
  assert(full > 3 * 28 * CHARGING_LOGO_H * 0.95);
  for (int l = 1; l <= 100; l++) { // the colour follows the charge
    charging_logo_render(px, l / 100.0f, -1);
    int n = orange();
    assert(n > last && n > full * (l - 1.5f) / 100 &&
           n < full * (l + 1.5f) / 100);
    last = n;
  }
  /* A third fills the first slash and leaves the others empty. */
  charging_logo_render(px, 1 / 3.0f, -1);
  uint16_t *mid = px + CHARGING_LOGO_H / 2 * CHARGING_LOGO_W;
  assert(mid[33] >> 11 == 31 && mid[70] >> 11 < 6 && mid[106] >> 11 < 6);
  puts("charging_logo ok");
  return 0;
}
