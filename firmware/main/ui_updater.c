#include "ui_updater.h"
#include "battery.h"
#include "ble.h"
#include "button.h"
#include "charging_logo.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "lcd.h"
#include "power.h"
#include "settings.h"
#include "snake.h"
#include "target_config.h"
#include "throttle.h"
#include "version.h"
#include "viber.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define TAG "UI_UPDATER"

#define KM_TO_MI 0.621371f

typedef enum {
  UI_CMD_UPDATE_SPEED,
  UI_CMD_UPDATE_SPEED_UNIT,
  UI_CMD_UPDATE_BATTERY_PERCENTAGE,
  UI_CMD_UPDATE_SKATE_BATTERY_PERCENTAGE,
  UI_CMD_UPDATE_SKATE_BATTERY_VOLTAGE,
  UI_CMD_UPDATE_CONNECTION_ICON,
  UI_CMD_UPDATE_TRIP_DISTANCE,
  UI_CMD_RESET_TRIP_DISTANCE,
  UI_CMD_UPDATE_AUX_INDICATOR,
  UI_CMD_UPDATE_REMOTE_ICON,
  UI_CMD_RESET_SKATE_DISPLAY,
  UI_CMD_UPDATE_RX_FW,
} ui_cmd_type_t;

typedef struct {
  ui_cmd_type_t type;
  uint8_t receiver; // Receiver slot the payload belongs to (0 unless dual)
  union {
    int32_t speed;
    bool speed_unit_mph;
    struct {
      int percentage;
      bool is_charging;
    } battery;
    int skate_percentage;
    float skate_voltage;
    struct {
      uint8_t quality;
      bool connected;
    } connection;
    float trip_km;
    bool aux_state;
    bool shutdown_pending;
    char rx_fw[12];
  } data;
} ui_cmd_t;

/* The home screen exists in two layouts: the default one with a single
 * receiver column, and home_screen_dual, which repeats the link icon, board
 * battery arc and odometer once per receiver. Which one is live follows the
 * dual_connection preference. Everything downstream talks to these bindings
 * instead of `objects` directly so the update paths are identical in both. */
#define UI_MAX_RECEIVERS BLE_MAX_RECEIVERS

typedef struct {
  lv_obj_t *screen;
  lv_obj_t *speedlabel;
  lv_obj_t *static_speed;
  lv_obj_t *static_odometer_text;
  lv_obj_t *throttle_warning;
  lv_obj_t *remote_arc;
  lv_obj_t *remote_battery_text;
  lv_obj_t *remote_icon;
  lv_obj_t *aux_output;
  uint8_t receiver_count;
  lv_obj_t *skate_arc[UI_MAX_RECEIVERS];
  lv_obj_t *skate_battery_text[UI_MAX_RECEIVERS];
  lv_obj_t *skateboard_icon[UI_MAX_RECEIVERS];
  lv_obj_t *connection_icon[UI_MAX_RECEIVERS];
  lv_obj_t *odometer[UI_MAX_RECEIVERS];
} home_widgets_t;

static home_widgets_t home_ui;

static QueueHandle_t ui_cmd_queue = NULL;
static SemaphoreHandle_t lvgl_mutex = NULL;
static const TickType_t LVGL_MUTEX_TIMEOUT = pdMS_TO_TICKS(50);
static lv_timer_t *splash_transition_timer = NULL;
static bool splash_transition_active = false;

// Written by the BLE/UI tasks, read when drawing.
static atomic_bool speed_unit_mph;
static _Atomic float total_trip_km;
/* Per widget column, the last distance, so a unit change can redraw it. */
static float column_km[UI_MAX_RECEIVERS];
static int8_t rendered_unit = -1; // unit shown on the bound screen, -1 = stale

static lv_obj_t *get_current_screen(void) { return lv_screen_active(); }

static void bind_single_home_widgets(void) {
  memset(&home_ui, 0, sizeof(home_ui));
  home_ui.screen = objects.home_screen;
  home_ui.speedlabel = objects.speedlabel;
  home_ui.static_speed = objects.static_speed;
  home_ui.static_odometer_text = objects.static_odometer_text;
  home_ui.throttle_warning = objects.throttle_not_calibrated_text;
  home_ui.remote_arc = objects.remote_arc;
  home_ui.remote_battery_text = objects.controller_battery_text;
  home_ui.remote_icon = objects.remote_icon;
  home_ui.aux_output = objects.aux_output;
  home_ui.receiver_count = 1;
  home_ui.skate_arc[0] = objects.skateboard_arc;
  home_ui.skate_battery_text[0] = objects.skate_battery_text;
  home_ui.skateboard_icon[0] = objects.skateboard_icon;
  home_ui.connection_icon[0] = objects.connection_icon;
  home_ui.odometer[0] = objects.odometer;
}

/* home_screen_dual repeats the receiver widgets, `_1` for the first receiver
 * and `_2` for the second. The board icon is the exception: on dual_throttle
 * EEZ nested skateboard_icon_2 inside skateboard_arc_1 (and vice versa), so
 * each icon is bound to the arc it actually lives in. */
static void bind_dual_home_widgets(void) {
  memset(&home_ui, 0, sizeof(home_ui));
  home_ui.screen = objects.home_screen_dual;
  home_ui.speedlabel = objects.speedlabel_1;
  home_ui.static_speed = objects.static_speed_1;
  home_ui.static_odometer_text = objects.static_odometer_text_1;
  home_ui.throttle_warning = objects.throttle_not_calibrated_text_1;
  home_ui.remote_arc = objects.remote_arc_1;
  home_ui.remote_battery_text = objects.controller_battery_text_1;
  home_ui.remote_icon = objects.remote_icon_1;
  home_ui.aux_output = objects.aux_output_1;
  home_ui.receiver_count = 2;

  home_ui.skate_arc[0] = objects.skateboard_arc_1;
  home_ui.skate_battery_text[0] = objects.skate_battery_text_1;
  home_ui.connection_icon[0] = objects.connection_icon_1;
  home_ui.odometer[0] = objects.odometer_1;

  home_ui.skate_arc[1] = objects.skateboard_arc_2;
  home_ui.skate_battery_text[1] = objects.skate_battery_text_2;
  home_ui.connection_icon[1] = objects.connection_icon_2;
  home_ui.odometer[1] = objects.odometer_2;

#ifdef CONFIG_TARGET_DUAL_THROTTLE
  home_ui.skateboard_icon[0] = objects.skateboard_icon_2;
  home_ui.skateboard_icon[1] = objects.skateboard_icon_1;
#else
  home_ui.skateboard_icon[0] = objects.skateboard_icon_1;
  home_ui.skateboard_icon[1] = objects.skateboard_icon_2;
#endif
}

lv_obj_t *ui_get_home_screen(void) {
  return home_ui.screen != NULL ? home_ui.screen : objects.home_screen;
}

void ui_set_dual_home_screen(bool enabled) {
  /* Rebinding and the screen swap belong in the same critical section: the
   * command processor reads home_ui under this mutex. Waits, rather than
   * rebinding unlocked; callers are init and the USB task, never LVGL. */
  xSemaphoreTake(lvgl_mutex, portMAX_DELAY);

  lv_obj_t *previous = home_ui.screen;

  if (enabled) {
    bind_dual_home_widgets();
  } else {
    bind_single_home_widgets();
  }
  rendered_unit = -1;

  // Swap live if a home screen is what the user is currently looking at.
  if (previous != NULL && previous != home_ui.screen &&
      home_ui.screen != NULL && get_current_screen() == previous) {
    lv_screen_load(home_ui.screen);
    lv_obj_invalidate(home_ui.screen);
  }

  give_lvgl_mutex();

  // The other layout's widgets are stale; refresh what won't update soon.
  ui_update_speed_unit(speed_unit_mph); // also redraws the distances
  ui_update_connection_icon();
  ui_update_aux_output_indicator();

  ESP_LOGI(TAG, "Home screen layout: %s receiver",
           home_ui.receiver_count > 1 ? "dual" : "single");
}

/* On the single-receiver screen every slot shares one set of widgets, so
 * report the aggregate ("whichever receiver is up") state for it. The dual
 * screen has real per-slot widgets and reads per-slot telemetry. */
static bool receiver_is_connected(int idx) {
  return home_ui.receiver_count <= 1 ? ble_is_connected()
                                     : ble_receiver_is_connected(idx);
}

static bool receiver_get_rssi(int idx, int8_t *out_rssi) {
  if (home_ui.receiver_count <= 1) {
    for (int i = 0; i < UI_MAX_RECEIVERS; i++) {
      if (ble_receiver_get_rssi(i, out_rssi))
        return true;
    }
    return false;
  }
  return ble_receiver_get_rssi(idx, out_rssi);
}

static float receiver_bms_voltage(int idx) {
  return home_ui.receiver_count <= 1 ? ble_get_bms_total_voltage()
                                     : ble_receiver_get_bms_total_voltage(idx);
}

static int receiver_bms_percentage(int idx) {
  return home_ui.receiver_count <= 1
             ? ble_get_bms_battery_percentage()
             : ble_receiver_get_bms_battery_percentage(idx);
}

static float receiver_vesc_voltage(int idx) {
  return home_ui.receiver_count <= 1 ? ble_get_vesc_voltage()
                                     : ble_receiver_get_vesc_voltage(idx);
}

/** Map a receiver slot onto a widget column, or -1 when it has none. */
static int widget_slot_for_receiver(int receiver) {
  if (receiver < 0)
    return -1;
  if (home_ui.receiver_count <= 1)
    return 0; // Single column shows whichever receiver reported last
  return receiver < home_ui.receiver_count ? receiver : -1;
}

static uint8_t rssi_to_quality(int rssi) {
  if (rssi >= 0)
    return 0;
  int quality = ((rssi + 100) * 100) / 70;
  if (quality > 100)
    quality = 100;
  if (quality < 0)
    quality = 0;
  return (uint8_t)quality;
}

static void set_arc_indicator_color_for_pct(lv_obj_t *arc, int pct) {
  lv_color_t color;
  if (pct <= 15) {
    color = lv_color_make(255, 59, 48);
  } else if (pct <= 35) {
    color = lv_color_make(255, 149, 0);
  } else {
    color = lv_color_hex(0x04de71);
  }
  lv_obj_set_style_arc_color(arc, color, LV_PART_INDICATOR);
}

/* Gauges ease to each reading instead of jumping: the boot sweep runs 0 ->
 * reading, and a reading that lands mid-sweep retargets it. The target lives
 * in the gauge's user_data. The signal icon is a gauge too, stepping through
 * its bar images. */
#define GAUGE_EASE_MS 1200

static const void *const signal_imgs[] = {
    &img_no_connection, &img_connection_0, &img_33_connection,
    &img_66_connection, &img_100_connection};

static bool is_signal_icon(lv_obj_t *obj) {
  for (int i = 0; i < UI_MAX_RECEIVERS; i++) {
    if (obj == home_ui.connection_icon[i]) {
      return true;
    }
  }
  return false;
}

static bool is_skate_arc(lv_obj_t *obj) {
  for (int i = 0; i < UI_MAX_RECEIVERS; i++) {
    if (obj == home_ui.skate_arc[i]) {
      return true;
    }
  }
  return false;
}

/* Arcs run in tenths of a percent: whole percents are 2.6 degree jumps, which
 * the slow tail of an ease shows as steps. Tenths reach LVGL's 1 degree
 * limit. Callers still speak percent. */
#define GAUGE_FINE 10

static void arc_set_fine(lv_obj_t *arc, int32_t fine) {
  if (lv_arc_get_max_value(arc) != 100 * GAUGE_FINE) {
    lv_arc_set_range(arc, 0, 100 * GAUGE_FINE);
  }
  lv_arc_set_value(arc, fine);
}

static void arc_show_fine(lv_obj_t *arc, int32_t fine) {
  arc_set_fine(arc, fine);
  set_arc_indicator_color_for_pct(arc, fine / GAUGE_FINE);
}

static void gauge_show(lv_obj_t *gauge, int32_t v) {
  if (is_signal_icon(gauge)) {
    if (lv_image_get_src(gauge) != signal_imgs[v]) {
      lv_image_set_src(gauge, signal_imgs[v]);
    }
    return;
  }
  arc_show_fine(gauge, v * GAUGE_FINE);
}

static void gauge_settle_cb(lv_anim_t *a, int32_t fine) {
  arc_show_fine(a->var, fine);
}

static void gauge_settle_done(lv_anim_t *a) {
  gauge_show(a->var, (intptr_t)lv_obj_get_user_data(a->var));
}

void ui_ease_curve(lv_anim_t *a) {
  lv_anim_set_path_cb(a, lv_anim_path_custom_bezier3);
  lv_anim_set_bezier3_param(a, LV_BEZIER_VAL_FLOAT(0.33), LV_BEZIER_VAL_MAX,
                            LV_BEZIER_VAL_FLOAT(0.68), LV_BEZIER_VAL_MAX);
}

static void gauge_anim_from(lv_obj_t *gauge, int32_t from) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, gauge);
  lv_anim_set_duration(&a, GAUGE_EASE_MS);
  ui_ease_curve(&a);
  lv_anim_set_custom_exec_cb(&a, gauge_settle_cb);
  lv_anim_set_values(&a, from,
                     (intptr_t)lv_obj_get_user_data(gauge) * GAUGE_FINE);
  lv_anim_set_completed_cb(&a, gauge_settle_done);
  lv_anim_start(&a);
}

/** Show a reading, or retarget the sweep already running. Caller holds
 *  lvgl_mutex. */
static void gauge_set(lv_obj_t *gauge, int value) {
  lv_obj_set_user_data(gauge, (void *)(intptr_t)value);
  lv_anim_t *a = lv_anim_get(gauge, NULL);
  if (a != NULL) {
    if (a->custom_exec_cb == gauge_settle_cb &&
        a->end_value != value * GAUGE_FINE) {
      // Restart from where the sweep is, toward the new reading.
      int32_t from = lv_arc_get_value(gauge);
      lv_anim_custom_delete(a, gauge_settle_cb);
      gauge_anim_from(gauge, from);
    }
    return; // the shutdown fill owns the remote arc meanwhile
  }
  // A board's first reading sweeps up from empty, like at boot.
  if (value > 0 && is_skate_arc(gauge) && lv_arc_get_value(gauge) == 0) {
    gauge_anim_from(gauge, 0);
  } else {
    gauge_show(gauge, value);
  }
}

static const uint8_t signal_steps[] = {1, 2, 3, 4};
#define SIGNAL_SWEEP_STEPS (sizeof(signal_steps) / sizeof(signal_steps[0]))

static void signal_sweep_cb(lv_anim_t *a, int32_t v) {
  gauge_show(a->var, signal_steps[LV_MIN(v, SIGNAL_SWEEP_STEPS - 1)]);
}

/* The bars climb to full once, then settle on the live reading. */
static void signal_sweep(lv_obj_t *icon) {
  lv_obj_set_user_data(icon, (void *)(intptr_t)0);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, icon);
  lv_anim_set_custom_exec_cb(&a, signal_sweep_cb);
  lv_anim_set_values(&a, 0, SIGNAL_SWEEP_STEPS);
  lv_anim_set_duration(&a, GAUGE_EASE_MS);
  lv_anim_set_completed_cb(&a, gauge_settle_done);
  lv_anim_start(&a);
}

static void text_fade_cb(void *label, int32_t v) {
  lv_obj_set_style_text_opa(label, (lv_opa_t)v, 0);
}

static void text_fade_in(lv_obj_t *label) {
  if (label == NULL) {
    return;
  }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, label);
  lv_anim_set_exec_cb(&a, text_fade_cb);
  lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
  lv_anim_set_duration(&a, GAUGE_EASE_MS);
  ui_ease_curve(&a);
  lv_anim_start(&a);
}

static int remote_pct;
static bool remote_charging;
static bool shutdown_progress; // battery updates leave the arc alone meanwhile

/* Setting a label invalidates it even when the text is the same; the periodic
 * updates mostly resend what is shown. */
static void label_set(lv_obj_t *label, const char *text) {
  if (strcmp(lv_label_get_text(label), text) != 0) {
    lv_label_set_text(label, text);
  }
}

/** Caller holds lvgl_mutex. */
static void render_remote_battery(void) {
  if (home_ui.remote_battery_text != NULL) {
    char text[16];
    snprintf(text, sizeof(text), "%s%d%%",
             remote_charging ? LV_SYMBOL_CHARGE " " : "", remote_pct);
    label_set(home_ui.remote_battery_text, text);
  }
  if (home_ui.remote_arc != NULL) {
    gauge_set(home_ui.remote_arc, remote_pct);
  }
}

/* Arriving home: arcs sweep up to their readings, signal bars climb, text
 * fades in. Caller holds lvgl_mutex. */
static void home_gauge_sweep(void) {
  if (shutdown_progress) {
    return;
  }
  render_remote_battery();
  text_fade_in(home_ui.speedlabel);
  text_fade_in(home_ui.static_speed);
  text_fade_in(home_ui.static_odometer_text);
  text_fade_in(home_ui.remote_battery_text);
  lv_obj_t *arcs[1 + UI_MAX_RECEIVERS] = {home_ui.remote_arc};
  for (int i = 0; i < home_ui.receiver_count; i++) {
    text_fade_in(home_ui.odometer[i]);
    text_fade_in(home_ui.skate_battery_text[i]);
    arcs[1 + i] = home_ui.skate_arc[i];
    if (home_ui.connection_icon[i] != NULL) {
      signal_sweep(home_ui.connection_icon[i]);
    }
  }
  for (int i = 0; i < 1 + home_ui.receiver_count; i++) {
    if (arcs[i] != NULL) {
      gauge_anim_from(arcs[i], 0); // to the target gauge_set left in user_data
    }
  }
}

#define CHARGING_FRAME_MS 33
#define CHARGING_GLOW_MS 2000 // one run of the light through the logo
#define CHARGED_PCT 90 // a full cell can settle this low once the charger stops

static float charging_level; // what the logo shows, easing toward the charge

static int charging_pct(void) {
  return !remote_charging && remote_pct >= CHARGED_PCT ? 100 : remote_pct;
}

static void charging_logo_draw(void) {
  static lv_draw_buf_t img;
  static uint16_t *px;
  const uint32_t stride = CHARGING_LOGO_W * 2;
  if (px == NULL) {
    px = heap_caps_malloc(stride * CHARGING_LOGO_H, MALLOC_CAP_SPIRAM);
    if (px == NULL) {
      return;
    }
    lv_draw_buf_init(&img, CHARGING_LOGO_W, CHARGING_LOGO_H,
                     LV_COLOR_FORMAT_RGB565, stride, px,
                     stride * CHARGING_LOGO_H);
    lv_image_set_src(objects.charging_logo, &img);
  }
  charging_logo_render(px, charging_level,
                       remote_charging ? lv_tick_get() % CHARGING_GLOW_MS /
                                             (float)CHARGING_GLOW_MS
                                       : -1);
  lv_obj_invalidate(objects.charging_logo);
}

static void charging_timer_cb(lv_timer_t *timer) {
  if (lv_screen_active() != objects.charging_screen) {
    lv_timer_pause(timer);
    return;
  }
  if (lcd_get_backlight() == 0) {
    return; // nobody sees it
  }
  charging_level += (charging_pct() / 100.0f - charging_level) * 0.06f;
  charging_logo_draw();
}

static void charging_update(void) {
  lv_label_set_text_fmt(objects.charging_screen_percentage, "%d",
                        charging_pct());
  lv_obj_align_to(objects.charging_percent_sign,
                  objects.charging_screen_percentage, LV_ALIGN_OUT_RIGHT_TOP, 4,
                  12);
  lv_label_set_text(objects.charging_note, remote_charging ? "Charging"
                                           : charging_pct() == 100
                                               ? "Fully charged"
                                               : "Not charging");
}

void ui_charging_start(void) {
  static lv_timer_t *timer;
  int pct = battery_get_percentage();
  if (remote_pct == 0 && pct > 0) { // just plugged in: no update has come yet
    remote_pct = pct;
    remote_charging = battery_is_charging();
  }
  charging_update();
  charging_level = 0; // fills up once the screen is lit
  charging_logo_draw();
  if (timer == NULL) {
    timer = lv_timer_create(charging_timer_cb, CHARGING_FRAME_MS, NULL);
  }
  lv_timer_resume(timer);
}

/* Draws one column's distance in the active unit. Caller holds lvgl_mutex. */
static void render_distance(int slot) {
  if (slot < 0 || home_ui.odometer[slot] == NULL)
    return;
  char buf[16];
  float km = column_km[slot];
  snprintf(buf, sizeof(buf), "%.1f", speed_unit_mph ? km * KM_TO_MI : km);
  lv_label_set_text(home_ui.odometer[slot], buf);
}

lv_obj_t *ui_get_remote_arc(void) { return home_ui.remote_arc; }

static lv_color_t shutdown_track; // the arc's own background, put back after
#define SHUTDOWN_GREEN lv_color_hex(0x04de71)

_Static_assert(SHUTDOWN_PROGRESS_MAX == 100 * GAUGE_FINE,
               "the shutdown fill writes arc units directly");

void ui_set_shutdown_progress(int32_t progress) {
  if (home_ui.remote_arc == NULL) {
    return;
  }
  arc_set_fine(home_ui.remote_arc, progress);
  /* The green drains to grey as the red fill takes over. */
  lv_obj_set_style_arc_color(
      home_ui.remote_arc,
      lv_color_mix(shutdown_track, SHUTDOWN_GREEN,
                   (uint8_t)(progress * 255 / SHUTDOWN_PROGRESS_MAX)),
      LV_PART_MAIN);
}

void ui_show_shutdown_progress(bool on) {
  bool was_on = shutdown_progress;
  shutdown_progress = on;
  if (!on) {
    if (was_on && home_ui.remote_arc != NULL) {
      lv_obj_set_style_arc_color(home_ui.remote_arc, shutdown_track,
                                 LV_PART_MAIN);
    }
    render_remote_battery();
    return;
  }
  if (home_ui.remote_arc != NULL) {
    lv_anim_delete(home_ui.remote_arc, NULL);
    if (!was_on) {
      shutdown_track =
          lv_obj_get_style_arc_color(home_ui.remote_arc, LV_PART_MAIN);
    }
    lv_obj_set_style_arc_color(home_ui.remote_arc, lv_color_make(255, 59, 48),
                               LV_PART_INDICATOR);
    ui_set_shutdown_progress(0); // all green, no red yet
  }
  if (home_ui.remote_battery_text != NULL) {
    lv_label_set_text(home_ui.remote_battery_text, "shut off");
  }
}

static void splash_fade_up_timer_cb(lv_timer_t *timer) {
  (void)timer;
  lcd_fade_to_saved_brightness();
}

void ui_updater_init(void) {
  lvgl_mutex = xSemaphoreCreateMutex();
  if (lvgl_mutex == NULL) {
    ESP_LOGE(TAG, "Failed to create LVGL mutex");
  } else {
    ESP_LOGI(TAG, "LVGL mutex created with priority inheritance");
  }

  ui_cmd_queue = xQueueCreate(UI_CMD_QUEUE_SIZE, sizeof(ui_cmd_t));
  if (ui_cmd_queue == NULL) {
    ESP_LOGE(TAG, "Failed to create UI command queue");
  } else {
    ESP_LOGI(TAG, "UI command queue created (size: %d)", UI_CMD_QUEUE_SIZE);
  }
}

bool take_lvgl_mutex(void) {
  if (lvgl_mutex == NULL)
    return false;
  return xSemaphoreTake(lvgl_mutex, LVGL_MUTEX_TIMEOUT) == pdTRUE;
}

SemaphoreHandle_t get_lvgl_mutex_handle(void) { return lvgl_mutex; }

void give_lvgl_mutex(void) {
  if (lvgl_mutex != NULL) {
    xSemaphoreGive(lvgl_mutex);
  }
}

static bool ui_queue_send(ui_cmd_t *cmd) {
  if (ui_cmd_queue == NULL) {
    return false;
  }

  if (xQueueSend(ui_cmd_queue, cmd, 0) != pdTRUE) {
    // Queue full - remove oldest and try again
    ui_cmd_t dummy;
    xQueueReceive(ui_cmd_queue, &dummy, 0);
    return xQueueSend(ui_cmd_queue, cmd, 0) == pdTRUE;
  }
  return true;
}

void ui_update_speed(int32_t value) {
  if (power_is_entering_off_mode() || !home_ui.speedlabel)
    return;

  static int32_t last_value = -1;

  // Only update if value has changed
  if (value != last_value) {
    ui_cmd_t cmd = {.type = UI_CMD_UPDATE_SPEED, .data.speed = value};
    if (ui_queue_send(&cmd)) {
      last_value = value;
    }
  }
}

void ui_update_battery_percentage(int percentage) {
  if (power_is_entering_off_mode())
    return;
  if (home_ui.remote_battery_text == NULL)
    return;

  bool is_charging = battery_is_charging();

  ui_cmd_t cmd = {
      .type = UI_CMD_UPDATE_BATTERY_PERCENTAGE,
      .data.battery = {.percentage = percentage, .is_charging = is_charging}};
  ui_queue_send(&cmd);
}

void ui_update_skate_battery_percentage(int receiver, int percentage) {
  if (power_is_entering_off_mode())
    return;
  int slot = widget_slot_for_receiver(receiver);
  if (slot < 0 || home_ui.skate_battery_text[slot] == NULL)
    return;

  ui_cmd_t cmd = {.type = UI_CMD_UPDATE_SKATE_BATTERY_PERCENTAGE,
                  .receiver = (uint8_t)slot,
                  .data.skate_percentage = percentage};
  ui_queue_send(&cmd);
}

void ui_update_skate_battery_voltage_display(int receiver, float voltage) {
  if (power_is_entering_off_mode())
    return;
  int slot = widget_slot_for_receiver(receiver);
  if (slot < 0 || home_ui.skate_battery_text[slot] == NULL)
    return;

  ui_cmd_t cmd = {.type = UI_CMD_UPDATE_SKATE_BATTERY_VOLTAGE,
                  .receiver = (uint8_t)slot,
                  .data.skate_voltage = voltage};
  ui_queue_send(&cmd);
}

void ui_reset_skate_display(int receiver) {
  int slot = widget_slot_for_receiver(receiver);
  if (slot < 0)
    return;

  ui_cmd_t cmd = {.type = UI_CMD_RESET_SKATE_DISPLAY,
                  .receiver = (uint8_t)slot};
  ui_queue_send(&cmd);
}

void ui_update_connection_icon(void) {
  if (power_is_entering_off_mode())
    return;

  for (int i = 0; i < home_ui.receiver_count; i++) {
    if (home_ui.connection_icon[i] == NULL &&
        home_ui.skateboard_icon[i] == NULL)
      continue;

    bool connected = receiver_is_connected(i);
    int8_t rssi = 0;
    uint8_t quality = 0;
    if (connected && receiver_get_rssi(i, &rssi)) {
      quality = rssi_to_quality(rssi);
    }

    ui_cmd_t cmd = {
        .type = UI_CMD_UPDATE_CONNECTION_ICON,
        .receiver = (uint8_t)i,
        .data.connection = {.quality = quality, .connected = connected}};
    ui_queue_send(&cmd);
  }
}

void ui_update_trip_distance(int receiver, float trip_km_val) {
  if (power_is_entering_off_mode())
    return;
  int slot = widget_slot_for_receiver(receiver);
  if (slot < 0 || home_ui.odometer[slot] == NULL)
    return;

  total_trip_km = trip_km_val;

  ui_cmd_t cmd = {.type = UI_CMD_UPDATE_TRIP_DISTANCE,
                  .receiver = (uint8_t)slot,
                  .data.trip_km = trip_km_val};
  ui_queue_send(&cmd);
}

void ui_reset_trip_distance(void) {
  total_trip_km = 0.0f;

  for (int i = 0; i < home_ui.receiver_count; i++) {
    ui_cmd_t cmd = {.type = UI_CMD_RESET_TRIP_DISTANCE, .receiver = (uint8_t)i};
    ui_queue_send(&cmd);
  }
}

void ui_update_speed_unit(bool is_mph) {
  if (power_is_entering_off_mode() || !home_ui.static_speed)
    return;

  ui_cmd_t cmd = {.type = UI_CMD_UPDATE_SPEED_UNIT,
                  .data.speed_unit_mph = is_mph};
  ui_queue_send(&cmd);
}

static void speed_timer_cb(lv_timer_t *t) {
  (void)t;
  static settings_t config;
  static uint32_t seen_epoch = UINT32_MAX;
  if (seen_epoch != settings_epoch()) {
    seen_epoch = settings_epoch();
    settings_get(&config);
    ui_update_speed_unit(config.speed_unit_mph);
  }
  if (ble_is_connected()) {
    ui_update_speed(settings_speed(&config, ble_get_erpm()));
  }
}

static void battery_timer_cb(lv_timer_t *t) {
  (void)t;
  static int displayed_percentage = -1;
  static uint32_t last_change_time = 0;
  const uint32_t RATE_LIMIT_MS = 5000;
  static bool was_connected[UI_MAX_RECEIVERS];
  static settings_t config;
  static uint32_t seen_epoch = UINT32_MAX;

  if (seen_epoch != settings_epoch()) {
    seen_epoch = settings_epoch();
    settings_get(&config);
  }

  int battery_percentage = battery_get_percentage();

  if (battery_percentage >= 0) {
    int display_percentage = battery_percentage;

    if (displayed_percentage >= 0) {
      uint32_t current_time = esp_timer_get_time() / 1000;

      if (current_time - last_change_time >= RATE_LIMIT_MS) {
        if (battery_percentage > displayed_percentage) {
          display_percentage = displayed_percentage + 1;
          last_change_time = current_time;
        } else if (battery_percentage < displayed_percentage) {
          display_percentage = displayed_percentage - 1;
          last_change_time = current_time;
        } else {
          display_percentage = displayed_percentage;
        }
      } else {
        display_percentage = displayed_percentage;
      }
    }

    displayed_percentage = display_percentage;
    ui_update_battery_percentage(display_percentage);
  }

  for (int i = 0; i < home_ui.receiver_count; i++) {
    if (receiver_is_connected(i)) {
      was_connected[i] = true;
      float bms_voltage = receiver_bms_voltage(i);
      bool bms_connected = (bms_voltage > 0.1f);

      if (!bms_connected) {
        // No BMS: fall back to the VESC pack voltage. If the user told us
        // the cell count we can turn that into a percentage, else show volts.
        float vesc_voltage = receiver_vesc_voltage(i);
        if (vesc_voltage > 0.1f) {
          int estimated = battery_pack_percentage(
              vesc_voltage, config.battery_cells, config.battery_cell_type);
          if (estimated >= 0) {
            ui_update_skate_battery_percentage(i, estimated);
          } else {
            ui_update_skate_battery_voltage_display(i, vesc_voltage);
          }
        }
      } else {
        int skate_battery_percentage = receiver_bms_percentage(i);
        if (skate_battery_percentage >= 0) {
          ui_update_skate_battery_percentage(i, skate_battery_percentage);
        }
      }
    } else if (was_connected[i]) {
      was_connected[i] = false;
      ui_reset_skate_display(i);
    }
  }
}

static void connection_timer_cb(lv_timer_t *t) {
  (void)t;
  ui_update_connection_icon();
}

/* Applies queued UI commands. An LVGL timer, so it runs in the LVGL task with
 * the mutex already held. */
static void ui_cmd_timer_cb(lv_timer_t *t) {
  (void)t;
  ui_cmd_t cmd;
  char str_buf[16];

  while (xQueueReceive(ui_cmd_queue, &cmd, 0) == pdTRUE) {
    // Only update if on home screen (for most commands)
    bool on_home = (get_current_screen() == home_ui.screen);
    // Widget column this command targets; commands without a receiver
    // leave `receiver` at 0, which is always a valid column.
    int slot = cmd.receiver < home_ui.receiver_count ? cmd.receiver : -1;

    switch (cmd.type) {
    case UI_CMD_UPDATE_SPEED:
      if (on_home && home_ui.speedlabel != NULL) {
        lv_label_set_text_fmt(home_ui.speedlabel, "%ld", cmd.data.speed);
      }
      break;

    case UI_CMD_UPDATE_SPEED_UNIT:
      // Re-sent at 20 Hz while connected, so only touch the labels when
      // the unit differs from what the bound screen shows.
      speed_unit_mph = cmd.data.speed_unit_mph;
      if (rendered_unit != (int8_t)cmd.data.speed_unit_mph) {
        if (home_ui.static_speed != NULL) {
          lv_label_set_text(home_ui.static_speed,
                            cmd.data.speed_unit_mph ? "mph" : "km/h");
        }
        if (home_ui.static_odometer_text != NULL) {
          lv_label_set_text(home_ui.static_odometer_text,
                            cmd.data.speed_unit_mph ? "odo mi" : "odo km");
        }
        for (int i = 0; i < home_ui.receiver_count; i++) {
          render_distance(i);
        }
        rendered_unit = (int8_t)cmd.data.speed_unit_mph;
      }
      break;

    case UI_CMD_UPDATE_BATTERY_PERCENTAGE:
      remote_pct = LV_CLAMP(0, cmd.data.battery.percentage, 100);
      remote_charging = cmd.data.battery.is_charging;
      if (on_home && !shutdown_progress) {
        render_remote_battery();
      }
      if (get_current_screen() == objects.charging_screen) {
        charging_update();
      }
      break;

    case UI_CMD_UPDATE_SKATE_BATTERY_PERCENTAGE:
      if (on_home && slot >= 0 && home_ui.skate_battery_text[slot] != NULL) {
        snprintf(str_buf, sizeof(str_buf), "%d%%", cmd.data.skate_percentage);
        label_set(home_ui.skate_battery_text[slot], str_buf);
        lv_obj_set_style_text_color(home_ui.skate_battery_text[slot],
                                    receiver_is_connected(slot)
                                        ? lv_color_white()
                                        : lv_color_make(48, 48, 48),
                                    LV_PART_MAIN);
      }
      if (on_home && slot >= 0 && home_ui.skate_arc[slot] != NULL) {
        gauge_set(home_ui.skate_arc[slot],
                  LV_CLAMP(0, cmd.data.skate_percentage, 100));
      }
      break;

    case UI_CMD_UPDATE_SKATE_BATTERY_VOLTAGE:
      if (on_home && slot >= 0 && home_ui.skate_battery_text[slot] != NULL) {
        int volts = (int)cmd.data.skate_voltage;
        int tenths = (int)((cmd.data.skate_voltage - volts) * 10 + 0.5f);
        if (tenths >= 10) {
          tenths = 0;
          volts++;
        }
        snprintf(str_buf, sizeof(str_buf), "%d.%dV", volts, tenths);
        label_set(home_ui.skate_battery_text[slot], str_buf);
        lv_obj_set_style_text_color(home_ui.skate_battery_text[slot],
                                    receiver_is_connected(slot)
                                        ? lv_color_white()
                                        : lv_color_make(48, 48, 48),
                                    LV_PART_MAIN);
      }
      break;

    case UI_CMD_UPDATE_CONNECTION_ICON:
      if (on_home && slot >= 0 && home_ui.connection_icon[slot] != NULL) {
        int level = 0; // signal_imgs index
        if (cmd.data.connection.connected) {
          int q = cmd.data.connection.quality;
          level = q >= 30 ? 4 : q >= 15 ? 3 : q >= 5 ? 2 : 1;
        }
        gauge_set(home_ui.connection_icon[slot], level);
      }
      if (on_home && slot >= 0 && home_ui.skateboard_icon[slot] != NULL) {
        lv_image_set_src(home_ui.skateboard_icon[slot],
                         cmd.data.connection.connected
                             ? &img_skateboard_icon_connected
                             : &img_skateboard_no_connection);
      }
      break;

    case UI_CMD_UPDATE_TRIP_DISTANCE: // off-screen too: kept for return
      if (slot >= 0) {
        column_km[slot] = cmd.data.trip_km;
        render_distance(slot);
      }
      break;

    case UI_CMD_RESET_TRIP_DISTANCE:
      if (slot >= 0) {
        column_km[slot] = 0.0f;
        render_distance(slot);
      }
      break;

    case UI_CMD_UPDATE_AUX_INDICATOR:
      if (home_ui.aux_output != NULL) {
        if (cmd.data.aux_state) {
          lv_obj_set_style_opa(home_ui.aux_output, LV_OPA_COVER, 0);
        } else {
          lv_obj_set_style_opa(home_ui.aux_output, LV_OPA_TRANSP, 0);
        }
      }
      break;

    case UI_CMD_UPDATE_REMOTE_ICON:
      if (home_ui.remote_icon != NULL) {
        lv_image_set_src(home_ui.remote_icon, cmd.data.shutdown_pending
                                                  ? &img_power
                                                  : &img_remote_icon);
        // The power glyph sits lower in its image; lift it to centre.
        lv_obj_set_style_translate_y(home_ui.remote_icon,
                                     cmd.data.shutdown_pending ? -3 : 0,
                                     LV_PART_MAIN);
      }
      break;

    case UI_CMD_RESET_SKATE_DISPLAY:
      if (on_home && slot >= 0 && home_ui.skate_battery_text[slot] != NULL) {
        lv_label_set_text(home_ui.skate_battery_text[slot], "--");
        lv_obj_set_style_text_color(home_ui.skate_battery_text[slot],
                                    lv_color_make(48, 48, 48), LV_PART_MAIN);
      }
      if (on_home && slot >= 0 && home_ui.skate_arc[slot] != NULL) {
        gauge_set(home_ui.skate_arc[slot], 0);
      }
      // Aux is a remote-wide indicator; clear it once no receiver is left.
      if (home_ui.aux_output != NULL && !ble_is_connected()) {
        lv_obj_set_style_opa(home_ui.aux_output, LV_OPA_TRANSP, 0);
      }
      break;

    case UI_CMD_UPDATE_RX_FW:
      lv_label_set_text(objects.rx_firmware_text, cmd.data.rx_fw);
      if (splash_transition_timer != NULL) {
        lv_timer_set_period(splash_transition_timer, SPLASH_RX_SHOWN_MS);
        lv_timer_reset(splash_transition_timer);
      }
      break;
    }
  }
}

void ui_start_update_tasks(void) {
  xSemaphoreTake(lvgl_mutex, portMAX_DELAY);
  lv_timer_create(ui_cmd_timer_cb, UI_CMD_PERIOD_MS, NULL);
  lv_timer_create(speed_timer_cb, SPEED_UPDATE_MS, NULL);
  lv_timer_create(battery_timer_cb, BATTERY_UPDATE_MS, NULL);
  lv_timer_create(connection_timer_cb, CONNECTION_UPDATE_MS, NULL);
  give_lvgl_mutex();
}

void ui_sync_throttle_warning(void) {
  if (home_ui.throttle_warning == NULL)
    return;
  if (xSemaphoreTake(lvgl_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    if (throttle_is_calibrated()) {
      lv_obj_add_flag(home_ui.throttle_warning, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(home_ui.throttle_warning, LV_OBJ_FLAG_HIDDEN);
    }
    xSemaphoreGive(lvgl_mutex);
  }
}

void ui_show_throttle_not_calibrated_text(void) {
  if (home_ui.throttle_warning == NULL)
    return;
  lv_obj_clear_flag(home_ui.throttle_warning, LV_OBJ_FLAG_HIDDEN);
}

void ui_update_aux_output_indicator(void) {
  if (home_ui.aux_output == NULL)
    return;

  bool aux_state = ble_get_receiver_aux_output_state();

  ui_cmd_t cmd = {.type = UI_CMD_UPDATE_AUX_INDICATOR,
                  .data.aux_state = aux_state};
  ui_queue_send(&cmd);
}

void ui_set_shutdown_pending_icon(bool pending) {
  ui_cmd_t cmd = {.type = UI_CMD_UPDATE_REMOTE_ICON,
                  .data.shutdown_pending = pending};
  ui_queue_send(&cmd);
}

static void splash_timer_cb(lv_timer_t *timer) {
  if (timer == splash_transition_timer) {
    splash_transition_timer = NULL;
  }
  splash_transition_active = false;

  if (snake_is_running()) {
    return;
  }

  lv_obj_t *home = ui_get_home_screen();
  lv_screen_load(home);
  home_gauge_sweep();

  // Home screen reached — activate BLE scanning and connection
  ble_resume();
  if (!throttle_is_calibrated()) {
    ui_show_throttle_not_calibrated_text();
  }
  lv_obj_invalidate(home);
}

bool ui_splash_is_active(void) { return splash_transition_active; }

void ui_splash_cancel(void) {
  if (splash_transition_timer != NULL) {
    lv_timer_delete(splash_transition_timer);
    splash_transition_timer = NULL;
  }
  splash_transition_active = false;
}

/** Fill in the splash screen's firmware version and BT MAC labels. */
static void splash_set_labels(void) {
  if (objects.firmware_text != NULL) {
    char version_str[64];
    snprintf(version_str, sizeof(version_str), "%s (%s)", FW_VERSION,
             TARGET_NAME);
    lv_label_set_text(objects.firmware_text, version_str);
  }
  if (objects.mac_addr_text != NULL) {
    uint8_t mac[6] = {0};
    char mac_str[18];
    esp_read_mac(mac, ESP_MAC_BT);
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0],
             mac[1], mac[2], mac[3], mac[4], mac[5]);
    lv_label_set_text(objects.mac_addr_text, mac_str);
  }
  // BLE starts with the splash; the version fills in if a receiver connects
  // before it ends (UI_CMD_UPDATE_RX_FW).
  lv_label_set_text(objects.rx_firmware_text, "---");
}

void ui_set_receiver_fw(const char *version) {
  ui_cmd_t cmd = {.type = UI_CMD_UPDATE_RX_FW};
  snprintf(cmd.data.rx_fw, sizeof(cmd.data.rx_fw), "%s", version);
  ui_queue_send(&cmd);
}

/** Show splash and schedule transition to home after 4s. Caller must hold LVGL
 * mutex. */
void ui_show_splash_then_home(void) {
  splash_set_labels();
  ble_resume(); // early, so the splash can show the receiver's version
  ui_splash_cancel();
  splash_transition_active = true;
  lv_screen_load(objects.splash_screen);
  lv_obj_invalidate(objects.splash_screen);
  splash_transition_timer =
      lv_timer_create(splash_timer_cb, SPLASH_HOLD_MS, NULL);
  lv_timer_set_repeat_count(splash_transition_timer, 1);
}

void ui_show_splash_screen(void) {
  splash_set_labels();
  ble_resume(); // early, so the splash can show the receiver's version
  lcd_set_backlight(0);
  ui_splash_cancel();
  splash_transition_active = true;
  lv_screen_load(objects.splash_screen);
  lv_obj_invalidate(objects.splash_screen);

  lv_timer_t *fade_timer =
      lv_timer_create(splash_fade_up_timer_cb, SPLASH_FADE_UP_DELAY_MS, NULL);
  lv_timer_set_repeat_count(fade_timer, 1);

  splash_transition_timer =
      lv_timer_create(splash_timer_cb, SPLASH_HOLD_MS, NULL);
  lv_timer_set_repeat_count(splash_transition_timer, 1);
}

void ui_fw_update_show(const char *from, const char *to) {
  xSemaphoreTake(lvgl_mutex, portMAX_DELAY);
  ui_splash_cancel(); // it would load home over this screen
  lv_label_set_text(objects.fw_update_from, from);
  lv_label_set_text(objects.fw_update_to, to);
  lv_label_set_text(objects.fw_update_status, "0%");
  lv_bar_set_value(objects.fw_update_bar, 0, LV_ANIM_OFF);
  lv_screen_load(objects.fw_update_screen);
  give_lvgl_mutex();
}

void ui_fw_update_progress(int pct) {
  xSemaphoreTake(lvgl_mutex, portMAX_DELAY);
  lv_bar_set_value(objects.fw_update_bar, pct, LV_ANIM_OFF);
  lv_label_set_text_fmt(objects.fw_update_status, "%d%%", pct);
  give_lvgl_mutex();
}

static void fw_update_home_cb(lv_timer_t *timer) {
  (void)timer;
  if (get_current_screen() != objects.fw_update_screen) {
    return; // something else (charging, shutdown) took over meanwhile
  }
  lv_screen_load(ui_get_home_screen());
  if (!throttle_is_calibrated()) {
    ui_show_throttle_not_calibrated_text();
  }
}

void ui_fw_update_done(bool ok) {
  xSemaphoreTake(lvgl_mutex, portMAX_DELAY);
  lv_label_set_text(objects.fw_update_status, ok ? "Updated" : "Update failed");
  lv_timer_t *t = lv_timer_create(fw_update_home_cb, 2000, NULL);
  lv_timer_set_repeat_count(t, 1);
  give_lvgl_mutex();
}

void ui_show_low_battery_screen(void) {
  xSemaphoreTake(lvgl_mutex, portMAX_DELAY);
  if (objects.low_battery_screen != NULL) {
    lv_screen_load(objects.low_battery_screen);
  }
  give_lvgl_mutex();
}

#ifndef CONFIG_GB_SNAKE_GAME
bool ui_handle_easter_egg_button_event(int event_raw) {
  (void)event_raw;
  return ui_splash_is_active();
}

bool snake_is_running(void) { return false; }
#endif
