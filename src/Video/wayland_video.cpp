#include "wayland_video.h"

#if CP0_WITH_WAYLAND

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <iostream>
#include <list>
#include <poll.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#include <wayland-client.h>

#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"

struct WaylandVideo::Impl {
    struct Output {
        wl_output *proxy = nullptr;
        std::string name;
    };

    struct Buffer {
        wl_buffer *proxy = nullptr;
        uint32_t *pixels = nullptr;
        size_t size = 0;
        bool busy = false;
    };

    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_compositor *compositor = nullptr;
    wl_subcompositor *subcompositor = nullptr;
    wl_shm *shm = nullptr;
    wl_seat *seat = nullptr;
    wl_pointer *pointer = nullptr;
    xdg_wm_base *wm_base = nullptr;
    wp_viewporter *viewporter = nullptr;
    std::list<Output> outputs;

    // A black window holds the picture, so 4:3 gets clean bars.
    wl_surface *window = nullptr;
    wp_viewport *window_viewport = nullptr;
    xdg_surface *shell_surface = nullptr;
    xdg_toplevel *toplevel = nullptr;
    wl_surface *picture = nullptr;
    wl_subsurface *subsurface = nullptr;
    wp_viewport *picture_viewport = nullptr;

    Buffer black;
    Buffer frames[3];
    Buffer *current = nullptr;
    unsigned frame_w = 0;
    unsigned frame_h = 0;

    int pending_w = 0;
    int pending_h = 0;
    int width = 0;
    int height = 0;
    bool configured = false;
    bool layout_changed = true;
    bool last_4x3 = false;
    bool closed = false;

    ~Impl() { disconnect(); }

    bool connect_to(const char *name);
    bool create_window(wl_output *output);
    bool create_buffer(Buffer &buffer, unsigned w, unsigned h);
    void destroy_buffer(Buffer &buffer);
    void destroy_frames();
    void pump();
    bool wait_configured();
    void disconnect();
};

namespace {

// Names of the desktop sockets to try; stale ones simply fail to connect.
std::vector<std::string> socket_names()
{
    const char *name = std::getenv("WAYLAND_DISPLAY");
    if (name && name[0]) return {name};

    std::vector<std::string> names;
    const char *dir = std::getenv("XDG_RUNTIME_DIR");
    DIR *dp = dir && dir[0] ? opendir(dir) : nullptr;
    if (!dp) return names;
    while (const dirent *entry = readdir(dp)) {
        const std::string file = entry->d_name;
        if (file.compare(0, 8, "wayland-") == 0 && file.find('.') == std::string::npos) {
            names.push_back(file);
        }
    }
    closedir(dp);
    std::sort(names.begin(), names.end());
    return names;
}

} // namespace

bool WaylandVideo::Impl::connect_to(const char *name)
{
    display = wl_display_connect(name);
    if (!display) return false;

    static const wl_output_listener output_listener = {
        [](void *, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t,
           const char *, const char *, int32_t) {},
        [](void *, wl_output *, uint32_t, int32_t, int32_t, int32_t) {},
        [](void *, wl_output *) {},
        [](void *, wl_output *, int32_t) {},
        [](void *data, wl_output *, const char *text) { static_cast<Output *>(data)->name = text; },
        [](void *, wl_output *, const char *) {},
    };
    static const xdg_wm_base_listener wm_listener = {
        [](void *, xdg_wm_base *base, uint32_t serial) { xdg_wm_base_pong(base, serial); },
    };
    // Version 1 of the pointer: only used to hide the mouse cursor.
    static wl_pointer_listener pointer_listener {};
    pointer_listener.enter = [](void *, wl_pointer *p, uint32_t serial, wl_surface *,
                                wl_fixed_t, wl_fixed_t) {
        wl_pointer_set_cursor(p, serial, nullptr, 0, 0);
    };
    pointer_listener.leave = [](void *, wl_pointer *, uint32_t, wl_surface *) {};
    pointer_listener.motion = [](void *, wl_pointer *, uint32_t, wl_fixed_t, wl_fixed_t) {};
    pointer_listener.button = [](void *, wl_pointer *, uint32_t, uint32_t, uint32_t, uint32_t) {};
    pointer_listener.axis = [](void *, wl_pointer *, uint32_t, uint32_t, wl_fixed_t) {};
    static wl_seat_listener seat_listener {};
    seat_listener.capabilities = [](void *data, wl_seat *s, uint32_t caps) {
        auto *self = static_cast<Impl *>(data);
        if ((caps & WL_SEAT_CAPABILITY_POINTER) && !self->pointer) {
            self->pointer = wl_seat_get_pointer(s);
            wl_pointer_add_listener(self->pointer, &pointer_listener, self);
        }
    };
    static const wl_registry_listener registry_listener = {
        [](void *data, wl_registry *reg, uint32_t id, const char *interface, uint32_t version) {
            auto *self = static_cast<Impl *>(data);
            const std::string type = interface;
            const auto bind = [&](const wl_interface &wanted, uint32_t v) {
                return wl_registry_bind(reg, id, &wanted, v);
            };
            if (type == wl_compositor_interface.name) {
                self->compositor = static_cast<wl_compositor *>(bind(wl_compositor_interface, 1));
            } else if (type == wl_subcompositor_interface.name) {
                self->subcompositor = static_cast<wl_subcompositor *>(bind(wl_subcompositor_interface, 1));
            } else if (type == wl_shm_interface.name) {
                self->shm = static_cast<wl_shm *>(bind(wl_shm_interface, 1));
            } else if (type == wp_viewporter_interface.name) {
                self->viewporter = static_cast<wp_viewporter *>(bind(wp_viewporter_interface, 1));
            } else if (type == xdg_wm_base_interface.name) {
                self->wm_base = static_cast<xdg_wm_base *>(bind(xdg_wm_base_interface, 1));
                xdg_wm_base_add_listener(self->wm_base, &wm_listener, self);
            } else if (type == wl_seat_interface.name && !self->seat) {
                self->seat = static_cast<wl_seat *>(bind(wl_seat_interface, 1));
                wl_seat_add_listener(self->seat, &seat_listener, self);
            } else if (type == wl_output_interface.name && version >= 4 && !self->window) {
                self->outputs.emplace_back();
                Output &output = self->outputs.back();
                output.proxy = static_cast<wl_output *>(bind(wl_output_interface, 4));
                wl_output_add_listener(output.proxy, &output_listener, &output);
            }
        },
        [](void *, wl_registry *, uint32_t) {},
    };

    registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registry_listener, this);
    // The first round trip lists the globals, the second their properties.
    if (wl_display_roundtrip(display) < 0 || wl_display_roundtrip(display) < 0) return false;
    if (!compositor || !subcompositor || !shm || !wm_base || !viewporter) return false;

    for (const Output &output : outputs) {
        if (output.name.compare(0, 4, "HDMI") == 0) return create_window(output.proxy);
    }
    return false;
}

bool WaylandVideo::Impl::create_window(wl_output *output)
{
    static const xdg_surface_listener surface_listener = {
        [](void *data, xdg_surface *surface, uint32_t serial) {
            auto *self = static_cast<Impl *>(data);
            xdg_surface_ack_configure(surface, serial);
            if (self->pending_w > 0 && self->pending_h > 0 &&
                (self->pending_w != self->width || self->pending_h != self->height)) {
                self->width = self->pending_w;
                self->height = self->pending_h;
                self->layout_changed = true;
            }
            self->configured = true;
        },
    };
    static xdg_toplevel_listener toplevel_listener {};
    toplevel_listener.configure = [](void *data, xdg_toplevel *, int32_t w, int32_t h, wl_array *) {
        auto *self = static_cast<Impl *>(data);
        self->pending_w = w;
        self->pending_h = h;
    };
    toplevel_listener.close = [](void *data, xdg_toplevel *) {
        static_cast<Impl *>(data)->closed = true;
    };

    window = wl_compositor_create_surface(compositor);
    window_viewport = wp_viewporter_get_viewport(viewporter, window);
    shell_surface = xdg_wm_base_get_xdg_surface(wm_base, window);
    xdg_surface_add_listener(shell_surface, &surface_listener, this);
    toplevel = xdg_surface_get_toplevel(shell_surface);
    xdg_toplevel_add_listener(toplevel, &toplevel_listener, this);
    xdg_toplevel_set_title(toplevel, "Retro-Zero");
    xdg_toplevel_set_app_id(toplevel, "retro-zero");
    xdg_toplevel_set_fullscreen(toplevel, output);
    wl_surface_commit(window);

    if (!wait_configured() || width <= 0 || height <= 0) return false;

    picture = wl_compositor_create_surface(compositor);
    picture_viewport = wp_viewporter_get_viewport(viewporter, picture);
    subsurface = wl_subcompositor_get_subsurface(subcompositor, picture, window);

    if (!create_buffer(black, 1, 1)) return false;
    black.pixels[0] = 0xff000000u;
    wl_surface_attach(window, black.proxy, 0, 0);
    wp_viewport_set_destination(window_viewport, width, height);
    wl_surface_damage(window, 0, 0, width, height);
    wl_surface_commit(window);
    return wl_display_roundtrip(display) >= 0;
}

bool WaylandVideo::Impl::create_buffer(Buffer &buffer, unsigned w, unsigned h)
{
    const int stride = static_cast<int>(w * 4u);
    const size_t size = static_cast<size_t>(stride) * h;
    const int fd = memfd_create("retro-zero-frame", MFD_CLOEXEC);
    if (fd < 0) return false;
    void *map = MAP_FAILED;
    if (ftruncate(fd, static_cast<off_t>(size)) == 0) {
        map = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    }
    if (map == MAP_FAILED) {
        close(fd);
        return false;
    }

    static const wl_buffer_listener listener = {
        [](void *data, wl_buffer *) { static_cast<Buffer *>(data)->busy = false; },
    };
    wl_shm_pool *pool = wl_shm_create_pool(shm, fd, static_cast<int32_t>(size));
    buffer.proxy = wl_shm_pool_create_buffer(pool, 0, static_cast<int>(w), static_cast<int>(h),
                                             stride, WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    wl_buffer_add_listener(buffer.proxy, &listener, &buffer);
    buffer.pixels = static_cast<uint32_t *>(map);
    buffer.size = size;
    buffer.busy = false;
    return true;
}

void WaylandVideo::Impl::destroy_buffer(Buffer &buffer)
{
    if (buffer.proxy) wl_buffer_destroy(buffer.proxy);
    if (buffer.pixels) munmap(buffer.pixels, buffer.size);
    buffer = Buffer {};
}

void WaylandVideo::Impl::destroy_frames()
{
    for (Buffer &frame : frames) destroy_buffer(frame);
    current = nullptr;
    frame_w = frame_h = 0;
}

// Handles pending events without blocking the emulation.
void WaylandVideo::Impl::pump()
{
    while (wl_display_prepare_read(display) != 0) {
        wl_display_dispatch_pending(display);
    }
    wl_display_flush(display);
    pollfd pfd {wl_display_get_fd(display), POLLIN, 0};
    if (poll(&pfd, 1, 0) > 0) {
        wl_display_read_events(display);
    } else {
        wl_display_cancel_read(display);
    }
    wl_display_dispatch_pending(display);
    if (wl_display_get_error(display) != 0 && !closed) {
        std::cerr << "wayland: connection to the desktop lost\n";
        closed = true;
    }
}

bool WaylandVideo::Impl::wait_configured()
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!configured && !closed && std::chrono::steady_clock::now() < deadline) {
        pump();
        if (!configured) usleep(2000);
    }
    return configured && !closed;
}

void WaylandVideo::Impl::disconnect()
{
    if (!display) return;
    destroy_frames();
    destroy_buffer(black);
    if (picture_viewport) wp_viewport_destroy(picture_viewport);
    if (subsurface) wl_subsurface_destroy(subsurface);
    if (picture) wl_surface_destroy(picture);
    if (toplevel) xdg_toplevel_destroy(toplevel);
    if (shell_surface) xdg_surface_destroy(shell_surface);
    if (window_viewport) wp_viewport_destroy(window_viewport);
    if (window) wl_surface_destroy(window);
    if (pointer) wl_pointer_destroy(pointer);
    if (seat) wl_seat_destroy(seat);
    for (Output &output : outputs) wl_output_destroy(output.proxy);
    if (viewporter) wp_viewporter_destroy(viewporter);
    if (wm_base) xdg_wm_base_destroy(wm_base);
    if (shm) wl_shm_destroy(shm);
    if (subcompositor) wl_subcompositor_destroy(subcompositor);
    if (compositor) wl_compositor_destroy(compositor);
    if (registry) wl_registry_destroy(registry);
    wl_display_flush(display);
    wl_display_disconnect(display);
    display = nullptr;
}

WaylandVideo::WaylandVideo() = default;
WaylandVideo::~WaylandVideo() = default;

bool WaylandVideo::init()
{
    for (const std::string &name : socket_names()) {
        impl_ = std::make_unique<Impl>();
        if (impl_->connect_to(name.c_str())) {
            std::cout << "wayland: fullscreen window " << impl_->width << "x" << impl_->height
                      << " on HDMI (" << name << ")\n";
            return true;
        }
        impl_.reset();
    }
    return false;
}

uint32_t *WaylandVideo::begin_frame(unsigned width, unsigned height)
{
    if (!impl_ || impl_->closed || width == 0 || height == 0) return nullptr;
    impl_->pump();
    if (impl_->closed) return nullptr;

    if (width != impl_->frame_w || height != impl_->frame_h) {
        impl_->destroy_frames();
        for (Impl::Buffer &frame : impl_->frames) {
            if (!impl_->create_buffer(frame, width, height)) {
                impl_->destroy_frames();
                return nullptr;
            }
        }
        impl_->frame_w = width;
        impl_->frame_h = height;
        impl_->layout_changed = true;
    }
    for (Impl::Buffer &frame : impl_->frames) {
        if (!frame.busy) {
            impl_->current = &frame;
            return frame.pixels;
        }
    }
    return nullptr;
}

void WaylandVideo::end_frame(bool aspect_4x3)
{
    if (!impl_ || !impl_->current) return;
    Impl &w = *impl_;

    const bool relayout = w.layout_changed || aspect_4x3 != w.last_4x3;
    if (relayout) {
        const int picture_w = aspect_4x3 ? std::min(w.width, w.height * 4 / 3) : w.width;
        wl_subsurface_set_position(w.subsurface, (w.width - picture_w) / 2, 0);
        wp_viewport_set_destination(w.picture_viewport, picture_w, w.height);
        wp_viewport_set_destination(w.window_viewport, w.width, w.height);
        w.layout_changed = false;
        w.last_4x3 = aspect_4x3;
    }
    wl_surface_attach(w.picture, w.current->proxy, 0, 0);
    wl_surface_damage(w.picture, 0, 0, INT32_MAX, INT32_MAX);
    wl_surface_commit(w.picture);
    wl_surface_commit(w.window); // the picture is applied with its parent
    w.current->busy = true;
    w.current = nullptr;
    wl_display_flush(w.display);
}

bool WaylandVideo::closed() const { return impl_ && impl_->closed; }
unsigned WaylandVideo::width() const { return impl_ ? static_cast<unsigned>(impl_->width) : 0; }
unsigned WaylandVideo::height() const { return impl_ ? static_cast<unsigned>(impl_->height) : 0; }

#else

struct WaylandVideo::Impl {};
WaylandVideo::WaylandVideo() = default;
WaylandVideo::~WaylandVideo() = default;
bool WaylandVideo::init() { return false; }
uint32_t *WaylandVideo::begin_frame(unsigned, unsigned) { return nullptr; }
void WaylandVideo::end_frame(bool) {}
bool WaylandVideo::closed() const { return false; }
unsigned WaylandVideo::width() const { return 0; }
unsigned WaylandVideo::height() const { return 0; }

#endif
