#ifndef CP0_WAYLAND_VIDEO_H
#define CP0_WAYLAND_VIDEO_H

#include <cstdint>
#include <memory>

// Fullscreen window on the HDMI output of a running Wayland desktop. The desktop
// owns the HDMI output, so drawing to its framebuffer would stay invisible.
// Frames are sent at their original size. They live in DMA buffers when possible,
// so the display hardware can scale and show them without compositing.
class WaylandVideo {
public:
    WaylandVideo();
    ~WaylandVideo();

    // Fails when no desktop is running or it has no HDMI output.
    bool init();

    // Returns the top left XRGB8888 pixel of a width * height picture to fill,
    // or nullptr when the frame should be skipped. Rows are stride pixels apart.
    // The picture is stretched, or centered with black bars for 4:3.
    uint32_t *begin_frame(unsigned width, unsigned height, bool aspect_4x3, unsigned &stride);

    // Shows the picture.
    void end_frame();

    // Handles pending desktop events. begin_frame() does this as well.
    void poll();

    // True once the window was closed or the desktop went away.
    bool closed() const;

    // True once the HDMI display was unplugged.
    bool output_lost() const;

    unsigned width() const;
    unsigned height() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

#endif // CP0_WAYLAND_VIDEO_H
