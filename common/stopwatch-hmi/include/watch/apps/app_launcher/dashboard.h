#pragma once
#include <lvgl.h>
namespace dashboard {
void attach(lv_obj_t *surface);
bool owns_panel();
void sync_menu(lv_obj_t *label, lv_obj_t *dot, lv_obj_t *clock, lv_obj_t *progress);
void resume();
void suspend();
const char* update();
}
