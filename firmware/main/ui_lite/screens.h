#ifndef EEZ_LVGL_UI_SCREENS_H
#define EEZ_LVGL_UI_SCREENS_H

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _objects_t {
    lv_obj_t *charging_screen;
    lv_obj_t *splash_screen;
    lv_obj_t *home_screen;
    lv_obj_t *low_battery_screen;
    lv_obj_t *home_screen_dual;
    lv_obj_t *fw_update_screen;
    lv_obj_t *charging_logo;
    lv_obj_t *charging_screen_percentage;
    lv_obj_t *charging_percent_sign;
    lv_obj_t *charging_note;
    lv_obj_t *mac_addr_text;
    lv_obj_t *firmware_text;
    lv_obj_t *mac;
    lv_obj_t *firmware;
    lv_obj_t *rx_firmware;
    lv_obj_t *rx_firmware_text;
    lv_obj_t *static_speed;
    lv_obj_t *speedlabel;
    lv_obj_t *throttle_not_calibrated_text;
    lv_obj_t *remote_arc;
    lv_obj_t *controller_battery_text;
    lv_obj_t *remote_icon;
    lv_obj_t *skateboard_arc;
    lv_obj_t *skate_battery_text;
    lv_obj_t *skateboard_icon;
    lv_obj_t *aux_output;
    lv_obj_t *static_odometer_text;
    lv_obj_t *connection_icon;
    lv_obj_t *odometer;
    lv_obj_t *obj0;
    lv_obj_t *obj1;
    lv_obj_t *batt_charging_main_1;
    lv_obj_t *static_speed_1;
    lv_obj_t *speedlabel_1;
    lv_obj_t *throttle_not_calibrated_text_1;
    lv_obj_t *remote_arc_1;
    lv_obj_t *controller_battery_text_1;
    lv_obj_t *remote_icon_1;
    lv_obj_t *skateboard_arc_1;
    lv_obj_t *skate_battery_text_1;
    lv_obj_t *skateboard_icon_1;
    lv_obj_t *odometer_2;
    lv_obj_t *aux_output_1;
    lv_obj_t *static_odometer_text_1;
    lv_obj_t *connection_icon_2;
    lv_obj_t *odometer_1;
    lv_obj_t *connection_icon_1;
    lv_obj_t *skateboard_arc_2;
    lv_obj_t *skate_battery_text_2;
    lv_obj_t *skateboard_icon_2;
    lv_obj_t *obj2;
    lv_obj_t *obj3;
    lv_obj_t *fw_update_from;
    lv_obj_t *obj4;
    lv_obj_t *fw_update_to;
    lv_obj_t *fw_update_bar;
    lv_obj_t *fw_update_status;
    lv_obj_t *obj5;
} objects_t;

extern objects_t objects;

enum ScreensEnum {
    SCREEN_ID_CHARGING_SCREEN = 1,
    SCREEN_ID_SPLASH_SCREEN = 2,
    SCREEN_ID_HOME_SCREEN = 3,
    SCREEN_ID_LOW_BATTERY_SCREEN = 4,
    SCREEN_ID_HOME_SCREEN_DUAL = 5,
    SCREEN_ID_FW_UPDATE_SCREEN = 6,
};

void create_screen_charging_screen();
void tick_screen_charging_screen();

void create_screen_splash_screen();
void tick_screen_splash_screen();

void create_screen_home_screen();
void tick_screen_home_screen();

void create_screen_low_battery_screen();
void tick_screen_low_battery_screen();

void create_screen_home_screen_dual();
void tick_screen_home_screen_dual();

void create_screen_fw_update_screen();
void tick_screen_fw_update_screen();

void tick_screen_by_id(enum ScreensEnum screenId);
void tick_screen(int screen_index);

void create_screens();




#ifdef __cplusplus
}
#endif

#endif /*EEZ_LVGL_UI_SCREENS_H*/