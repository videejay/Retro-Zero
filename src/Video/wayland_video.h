#ifndef CP0_WAYLAND_VIDEO_H
#define CP0_WAYLAND_VIDEO_H

#include <cstdint>
#include <memory>

// Fullscreen window on the HDMI output of a running Wayland desktop. The desktop
// owns the HDMI output, so drawing to its framebuffer would stay invisible.
// Frames are sent at their original size and scaled by the compositor.
class WaylandVideo {
public:
    WaylandVideo();
    ~WaylandVideo();

    // Fails when no desktop is running or it has no HDMI output.
    bool init();

    // Returns an XRGB8888 buffer of width * height pixels to fill, or nullptr
    // when the frame should be skipped. Follow up with end_frame().
    uint32_t *begin_frame(unsigned width, unsigned height);

    // Shows the buffer, stretched or as a centered 4:3 picture.
    void end_frame(bool aspect_4x3);

    // True once the window was closed or the desktop went away.
    bool closed() const;

    unsigned width() const;
    unsigned height() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

#endif // CP0_WAYLAND_VIDEO_H
