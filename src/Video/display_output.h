#ifndef CP0_DISPLAY_OUTPUT_H
#define CP0_DISPLAY_OUTPUT_H

#include <string>

// Returns the built-in SPI panel framebuffer. Honours LV_LINUX_FBDEV_DEVICE and
// falls back to /dev/fb0. fb numbering is not stable once HDMI is in use.
std::string find_panel_framebuffer();

// Returns the framebuffer of a connected HDMI output, or an empty string.
std::string find_connected_hdmi_framebuffer(const std::string &sys_class = "/sys/class");

#endif // CP0_DISPLAY_OUTPUT_H
