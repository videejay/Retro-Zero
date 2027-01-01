#include "hdmi_menu.h"

#include "../Video/fbdev_video.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

constexpr uint32_t kFrameMs = 16;
constexpr uint32_t kRetryMs = 2000;
// Whole-number enlargement keeps the small menu font readable on a TV.
constexpr unsigned kScale = 3;

FbdevVideo g_output;
lv_timer_t *g_timer = nullptr;
std::vector<uint16_t> g_screen; // copy of the launcher screen
std::vector<uint16_t> g_scaled;
unsigned g_width = 0;
unsigned g_height = 0;
bool g_open = false;
bool g_dirty = false;
bool g_drawn = false;     // g_screen holds the menu
bool g_dismissed = false; // the user closed the window
uint32_t g_next_try_ms = 0;

bool enabled()
{
    const char *value = std::getenv("CP0_HDMI_OUTPUT");
    return value && std::strcmp(value, "1") == 0;
}

void present()
{
    if (!g_open || !g_dirty) return;
    if (!g_output.has_window()) {
        g_dirty = !g_output.render_rgb565(g_screen.data(), g_width, g_height, g_width, false);
        return;
    }

    // Black bars above and below keep the proportions of the built-in screen.
    const unsigned width = g_width * kScale;
    const unsigned picture = g_height * kScale;
    const unsigned height = std::max(picture,
                                     width * g_output.height() / g_output.width() & ~1u);
    g_scaled.assign(static_cast<size_t>(width) * height, 0);
    uint16_t *dst = g_scaled.data() + static_cast<size_t>((height - picture) / 2) * width;
    for (unsigned y = 0; y < g_height; ++y) {
        const uint16_t *src = g_screen.data() + static_cast<size_t>(y) * g_width;
        const uint16_t *first = dst;
        for (unsigned x = 0; x < g_width; ++x) {
            for (unsigned i = 0; i < kScale; ++i) *dst++ = src[x];
        }
        for (unsigned i = 1; i < kScale; ++i) dst = std::copy(first, first + width, dst);
    }
    g_dirty = !g_output.render_rgb565(g_scaled.data(), width, height, width, false);
}

void close_output(bool keep_window)
{
    if (g_open) g_output.shutdown(keep_window);
    g_open = false;
}

// Follows the setting and the HDMI plug, and retries frames that were skipped.
void update(lv_timer_t *)
{
    if (!enabled()) {
        close_output(false);
        g_dismissed = false;
        return;
    }
    if (g_open) {
        g_output.poll_window();
        if (g_output.window_closed()) {
            g_dismissed = true;
            close_output(false);
        } else if (g_output.window_output_lost()) {
            close_output(false);
        }
    }
    // Keep looking for a desktop while drawing directly: it may start later.
    if (!g_dismissed && !(g_open && g_output.has_window()) &&
        static_cast<int32_t>(lv_tick_get() - g_next_try_ms) >= 0) {
        g_next_try_ms = lv_tick_get() + kRetryMs;
        const bool opened = g_output.init_hdmi_window() ||
                            (!g_open && g_output.init_hdmi_framebuffer());
        if (opened) {
            g_open = true;
            g_dirty = g_drawn; // until then a kept window shows the last game picture
            std::cout << "launcher: showing the menu on HDMI\n";
        }
    }
    present();
}

// Collects the areas LVGL redraws.
void on_flush(lv_event_t *event)
{
    auto *display = static_cast<lv_display_t *>(lv_event_get_user_data(event));
    const auto *area = static_cast<const lv_area_t *>(lv_event_get_param(event));
    const lv_draw_buf_t *buffer = lv_display_get_buf_active(display);
    if (!area || !buffer) return;

    const int32_t left = std::max<int32_t>(area->x1, 0);
    const int32_t right = std::min<int32_t>(area->x2, static_cast<int32_t>(g_width) - 1);
    const uint32_t stride = lv_draw_buf_width_to_stride(
        static_cast<uint32_t>(lv_area_get_width(area)), LV_COLOR_FORMAT_RGB565);
    for (int32_t y = std::max<int32_t>(area->y1, 0);
         left <= right && y <= area->y2 && y < static_cast<int32_t>(g_height); ++y) {
        const uint8_t *src = buffer->data + static_cast<size_t>(y - area->y1) * stride +
                             static_cast<size_t>(left - area->x1) * 2u;
        std::memcpy(&g_screen[static_cast<size_t>(y) * g_width + static_cast<size_t>(left)],
                    src, static_cast<size_t>(right - left + 1) * 2u);
    }
    g_dirty = g_drawn = true;
    // Also covers redraws right before a blocking step, such as a download.
    if (lv_display_flush_is_last(display)) present();
}

} // namespace

void hdmi_menu_start(lv_display_t *display)
{
    if (lv_display_get_color_format(display) != LV_COLOR_FORMAT_RGB565) return;
    g_width = static_cast<unsigned>(lv_display_get_horizontal_resolution(display));
    g_height = static_cast<unsigned>(lv_display_get_vertical_resolution(display));
    g_screen.assign(static_cast<size_t>(g_width) * g_height, 0);
    g_dirty = g_drawn = false;
    g_dismissed = false;
    g_next_try_ms = lv_tick_get();
    lv_display_add_event_cb(display, on_flush, LV_EVENT_FLUSH_START, display);
    g_timer = lv_timer_create(update, kFrameMs, nullptr);
    update(nullptr);
}

void hdmi_menu_stop(bool keep_window)
{
    if (g_timer) lv_timer_delete(g_timer);
    g_timer = nullptr;
    close_output(keep_window);
    g_scaled = {};
}
