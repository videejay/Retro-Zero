#ifndef CP0_FBDEV_VIDEO_H
#define CP0_FBDEV_VIDEO_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "libretro.h"
#include "wayland_video.h"

// Direct fbdev video backend (SPI panel or HDMI) for software frames and GLES2 readback frames.
class FbdevVideo {
public:
    enum class ViewMode {
        Fullscreen,
        Aspect4x3,
    };

    // Opens the framebuffer, maps it, and initializes scaling/backlight state.
    // With hdmi set, the screen is blanked on open and close and vsync is opt-in.
    bool init(const char *path = "/dev/fb0", bool hdmi = false);

    // Uses a fullscreen window on HDMI instead, when a desktop is running there.
    // Takes over a window kept by shutdown().
    bool init_hdmi_window();

    // Opens the framebuffer of a connected HDMI output.
    bool init_hdmi_framebuffer();

    bool has_window() const { return window_ != nullptr; }

    // Handles window events while no frames are rendered.
    void poll_window() { if (window_) window_->poll(); }

    // True once the display showing the window was unplugged.
    bool window_output_lost() const { return window_ && window_->output_lost(); }

    // True once the HDMI window was closed.
    bool window_closed() const { return window_ && window_->closed(); }

    // Unmaps and closes the framebuffer. With keep_window the HDMI window stays
    // open, showing its last picture, until the next init_hdmi_window().
    void shutdown(bool keep_window = false);

    // Fills the whole framebuffer with black.
    void clear();

    // Sets the pixel format used by software-rendered Libretro cores.
    void set_pixel_format(retro_pixel_format format);

    // Presents one software-rendered Libretro frame.
    void render(const void *data, unsigned width, unsigned height, size_t pitch);

    // Presents an RGB565 frame, optionally flipped vertically.
    // Returns false when the frame was skipped.
    bool render_rgb565(const uint16_t *data, unsigned width, unsigned height,
                       size_t pitch_pixels, bool bottom_up);

    // Presents Dreamcast RGBA8888 output with the current crop/conversion path.
    void render_dc_crop_rgba8888(const uint32_t *data, unsigned width, unsigned height);

    // Draws a diagnostic pattern directly to the framebuffer.
    void render_test_pattern(const char *label);

    // Adjusts LCD backlight by relative steps.
    void adjust_brightness_steps(int steps);

    // Toggles fullscreen versus 4:3 aspect-correct scaling.
    void toggle_view_mode();

    bool hdmi() const { return hdmi_; }
    bool aspect_4x3_enabled() const { return view_mode_ == ViewMode::Aspect4x3; }
    unsigned width() const { return width_; }
    unsigned height() const { return height_; }

private:
    void wait_for_vsync();
    void write_row(unsigned dst_x, unsigned dst_y, const uint16_t *src,
                   unsigned count, bool same_as_previous = false);
    bool init_backlight();
    void apply_default_brightness_from_env();
    void compute_destination(unsigned &dst_x, unsigned &dst_y,
                             unsigned &dst_w, unsigned &dst_h);
    void update_scale_luts(unsigned src_w, unsigned src_h,
                           unsigned dst_w, unsigned dst_h);
    bool read_int_file(const std::string &path, int &out) const;
    bool write_int_file(const std::string &path, int value) const;

    int fd_ = -1;
    bool hdmi_ = false;
    std::unique_ptr<WaylandVideo> window_;
    uint8_t *fb_ = nullptr;
    size_t fb_size_ = 0;
    unsigned width_ = 0;
    unsigned height_ = 0;
    unsigned bpp_ = 0;
    unsigned line_length_ = 0;
    retro_pixel_format core_format_ = RETRO_PIXEL_FORMAT_0RGB1555;
    bool vsync_enabled_ = true;
    bool vsync_supported_ = true;
    ViewMode view_mode_ = ViewMode::Fullscreen;
    bool clear_bars_next_frame_ = true;
    unsigned lut_src_w_ = 0;
    unsigned lut_src_h_ = 0;
    unsigned lut_dst_w_ = 0;
    unsigned lut_dst_h_ = 0;
    std::vector<unsigned> x_lut_;
    std::vector<unsigned> y_lut_;
    std::vector<uint16_t> row_rgb565_;
    std::vector<uint32_t> row_xrgb8888_;
    std::string backlight_brightness_path_;
    int backlight_min_ = 1;
    int backlight_max_ = 0;
    int backlight_cur_ = 0;
};

#endif // CP0_FBDEV_VIDEO_H
