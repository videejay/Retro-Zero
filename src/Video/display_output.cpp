#include "display_output.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <iostream>
#include <vector>

namespace {

std::vector<std::string> list_dir(const std::string &path)
{
    std::vector<std::string> names;
    DIR *dp = opendir(path.c_str());
    if (!dp) return names;
    while (dirent *entry = readdir(dp)) {
        if (entry->d_name[0] != '.') names.emplace_back(entry->d_name);
    }
    closedir(dp);
    return names;
}

std::string resolve_path(const std::string &path)
{
    char *resolved = realpath(path.c_str(), nullptr);
    if (!resolved) return "";
    std::string out = resolved;
    std::free(resolved);
    return out;
}

} // namespace

std::string find_panel_framebuffer()
{
    const char *forced = std::getenv("LV_LINUX_FBDEV_DEVICE");
    if (forced && forced[0]) return forced;

    std::ifstream in("/proc/fb");
    std::string line;
    while (std::getline(in, line)) {
        int fb_num = -1;
        // Older images use the fbtft driver, newer ones the DRM panel driver.
        const bool is_panel = line.find("fb_st7789v") != std::string::npos ||
                              line.find("panel-mipi") != std::string::npos;
        if (is_panel &&
            std::sscanf(line.c_str(), "%d", &fb_num) == 1) {
            return "/dev/fb" + std::to_string(fb_num);
        }
    }
    return "/dev/fb0";
}

std::string find_connected_hdmi_framebuffer(const std::string &sys_class)
{
    // Connectors are named like "card0-HDMI-A-1".
    for (const std::string &connector : list_dir(sys_class + "/drm")) {
        const size_t dash = connector.find("-HDMI-");
        if (dash == std::string::npos) continue;

        std::string status;
        std::ifstream(sys_class + "/drm/" + connector + "/status") >> status;
        if (status != "connected") continue;

        // The framebuffer belongs to this output when both share a parent device.
        const std::string card_device =
            resolve_path(sys_class + "/drm/" + connector.substr(0, dash) + "/device");
        if (card_device.empty()) continue;

        for (const std::string &fb : list_dir(sys_class + "/graphics")) {
            if (fb.compare(0, 2, "fb") != 0 || fb == "fbcon") continue;
            if (resolve_path(sys_class + "/graphics/" + fb + "/device") == card_device) {
                std::cout << "display: " << connector << " connected on /dev/" << fb << "\n";
                return "/dev/" + fb;
            }
        }
        std::cerr << "display: " << connector << " connected but has no framebuffer\n";
    }
    return "";
}
