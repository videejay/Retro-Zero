#ifndef CP0_HDMI_MENU_H
#define CP0_HDMI_MENU_H

#include "lvgl/lvgl.h"

// Mirrors the launcher to HDMI while the HDMI output setting is on and a
// display is connected. Call after the LVGL display was created.
void hdmi_menu_start(lv_display_t *display);

// Call before the LVGL display is deleted. With keep_window the HDMI window
// stays open for the game, so the desktop does not show up in between.
void hdmi_menu_stop(bool keep_window);

#endif // CP0_HDMI_MENU_H
