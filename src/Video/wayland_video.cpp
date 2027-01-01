#include "wayland_video.h"

#if CP0_WITH_WAYLAND

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <iostream>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <list>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#include <wayland-client.h>

#include "linux-dmabuf-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"

namespace {
constexpr uint32_t WL_DRM_FORMAT_XRGB8888 = 0x34325258; // fourcc XR24
}

struct WaylandVideo::Impl {
    struct Output {
        wl_output *proxy = nullptr;
        uint32_t id = 0;
        std::string name;
    };

    struct Buffer {
        wl_buffer *proxy = nullptr;
        uint32_t *pixels = nullptr;
        size_t size = 0;
        unsigned stride = 0; // pixels
        int dma_fd = -1;
        bool busy = false;

        // Keeps CPU caches coherent with the display hardware.
        void sync(uint64_t phase) const
        {
            if (dma_fd < 0) return;
            dma_buf_sync request {phase | DMA_BUF_SYNC_RW};
            ioctl(dma_fd, DMA_BUF_IOCTL_SYNC, &request);
        }
    };

    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_compositor *compositor = nullptr;
    wl_shm *shm = nullptr;
    wl_seat *seat = nullptr;
    wl_pointer *pointer = nullptr;
    xdg_wm_base *wm_base = nullptr;
    wp_viewporter *viewporter = nullptr;
    zwp_linux_dmabuf_v1 *dmabuf = nullptr;
    std::list<Output> outputs;

    wl_surface *window = nullptr;
    wp_viewport *window_viewport = nullptr;
    xdg_surface *shell_surface = nullptr;
    xdg_toplevel *toplevel = nullptr;

    Buffer black;
    Buffer frames[4];
    bool use_dma = true;
    Buffer *current = nullptr;
    unsigned frame_w = 0;
    unsigned frame_h = 0;
    unsigned picture_w = 0;

    int pending_w = 0;
    int pending_h = 0;
    int width = 0;
    int height = 0;
    bool configured = false;
    bool closed = false;
    uint32_t output_id = 0;
    bool output_lost = false;

    ~Impl() { disconnect(); }

    bool connect_to(const char *name);
    bool create_window(wl_output *output);
    static const wl_buffer_listener &buffer_listener();
    bool create_frame(Buffer &buffer, unsigned w, unsigned h);
    bool create_dma_buffer(Buffer &buffer, unsigned w, unsigned h);
    bool create_shm_buffer(Buffer &buffer, unsigned w, unsigned h);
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
            } else if (type == zwp_linux_dmabuf_v1_interface.name) {
                self->dmabuf = static_cast<zwp_linux_dmabuf_v1 *>(bind(zwp_linux_dmabuf_v1_interface, 1));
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
                output.id = id;
                output.proxy = static_cast<wl_output *>(bind(wl_output_interface, 4));
                wl_output_add_listener(output.proxy, &output_listener, &output);
            }
        },
        [](void *data, wl_registry *, uint32_t id) {
            auto *self = static_cast<Impl *>(data);
            if (self->window && id == self->output_id) self->output_lost = true;
        },
    };

    registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registry_listener, this);
    // The first round trip lists the globals, the second their properties.
    if (wl_display_roundtrip(display) < 0 || wl_display_roundtrip(display) < 0) return false;
    if (!compositor || !shm || !wm_base || !viewporter) return false;

    for (const Output &output : outputs) {
        if (output.name.compare(0, 4, "HDMI") == 0) {
            output_id = output.id;
            return create_window(output.proxy);
        }
    }
    return false;
}

bool WaylandVideo::Impl::create_window(wl_output *output)
{
    static const xdg_surface_listener surface_listener = {
        [](void *data, xdg_surface *surface, uint32_t serial) {
            auto *self = static_cast<Impl *>(data);
            xdg_surface_ack_configure(surface, serial);
            if (self->pending_w > 0 && self->pending_h > 0) {
                self->width = self->pending_w;
                self->height = self->pending_h;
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

    if (!create_shm_buffer(black, 1, 1)) return false;
    black.pixels[0] = 0xff000000u;
    wl_surface_attach(window, black.proxy, 0, 0);
    wp_viewport_set_destination(window_viewport, width, height);
    wl_surface_damage(window, 0, 0, width, height);
    wl_surface_commit(window);
    return wl_display_roundtrip(display) >= 0;
}

const wl_buffer_listener &WaylandVideo::Impl::buffer_listener()
{
    static const wl_buffer_listener listener = {
        [](void *data, wl_buffer *) { static_cast<Buffer *>(data)->busy = false; },
    };
    return listener;
}

// Prefers memory the display hardware can read; falls back to shared memory.
bool WaylandVideo::Impl::create_frame(Buffer &buffer, unsigned w, unsigned h)
{
    if (use_dma) {
        if (create_dma_buffer(buffer, w, h)) return true;
        std::cerr << "wayland: DMA buffers unavailable, using shared memory\n";
        destroy_frames();
        use_dma = false;
    }
    return create_shm_buffer(buffer, w, h);
}

bool WaylandVideo::Impl::create_dma_buffer(Buffer &buffer, unsigned w, unsigned h)
{
    if (!dmabuf) return false;
    const int heap = open("/dev/dma_heap/linux,cma", O_RDWR | O_CLOEXEC);
    if (heap < 0) return false;

    const unsigned stride = (w + 15u) & ~15u;
    dma_heap_allocation_data allocation {};
    allocation.len = static_cast<uint64_t>(stride) * 4u * h;
    allocation.fd_flags = O_RDWR | O_CLOEXEC;
    const int result = ioctl(heap, DMA_HEAP_IOCTL_ALLOC, &allocation);
    close(heap);
    if (result < 0) return false;
    const int fd = static_cast<int>(allocation.fd);

    void *map = mmap(nullptr, allocation.len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        close(fd);
        return false;
    }
    buffer.pixels = static_cast<uint32_t *>(map);
    buffer.size = allocation.len;
    buffer.stride = stride;
    buffer.dma_fd = fd;
    buffer.sync(DMA_BUF_SYNC_START);
    std::memset(map, 0, allocation.len);
    buffer.sync(DMA_BUF_SYNC_END);

    struct Reply {
        wl_buffer *proxy = nullptr;
        bool done = false;
    } reply;
    static const zwp_linux_buffer_params_v1_listener listener = {
        [](void *data, zwp_linux_buffer_params_v1 *, wl_buffer *proxy) {
            *static_cast<Reply *>(data) = {proxy, true};
        },
        [](void *data, zwp_linux_buffer_params_v1 *) { static_cast<Reply *>(data)->done = true; },
    };
    zwp_linux_buffer_params_v1 *params = zwp_linux_dmabuf_v1_create_params(dmabuf);
    zwp_linux_buffer_params_v1_add_listener(params, &listener, &reply);
    zwp_linux_buffer_params_v1_add(params, fd, 0, 0, stride * 4u, 0, 0); // linear
    zwp_linux_buffer_params_v1_create(params, static_cast<int32_t>(w), static_cast<int32_t>(h),
                                      WL_DRM_FORMAT_XRGB8888, 0);
    while (!reply.done && wl_display_roundtrip(display) >= 0) {}
    zwp_linux_buffer_params_v1_destroy(params);
    if (!reply.proxy) {
        destroy_buffer(buffer);
        return false;
    }
    buffer.proxy = reply.proxy;
    wl_buffer_add_listener(buffer.proxy, &buffer_listener(), &buffer);
    return true;
}

bool WaylandVideo::Impl::create_shm_buffer(Buffer &buffer, unsigned w, unsigned h)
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

    wl_shm_pool *pool = wl_shm_create_pool(shm, fd, static_cast<int32_t>(size));
    buffer.proxy = wl_shm_pool_create_buffer(pool, 0, static_cast<int>(w), static_cast<int>(h),
                                             stride, WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    wl_buffer_add_listener(buffer.proxy, &buffer_listener(), &buffer);
    buffer.pixels = static_cast<uint32_t *>(map);
    buffer.size = size;
    buffer.stride = w;
    buffer.busy = false;
    return true;
}

void WaylandVideo::Impl::destroy_buffer(Buffer &buffer)
{
    if (buffer.proxy) wl_buffer_destroy(buffer.proxy);
    if (buffer.pixels) munmap(buffer.pixels, buffer.size);
    if (buffer.dma_fd >= 0) close(buffer.dma_fd);
    buffer = Buffer {};
}

void WaylandVideo::Impl::destroy_frames()
{
    for (Buffer &frame : frames) destroy_buffer(frame);
    current = nullptr;
    frame_w = frame_h = picture_w = 0;
}

// Handles pending events without blocking the emulation.
void WaylandVideo::Impl::pump()
{
    while (wl_display_prepare_read(display) != 0) {
        wl_display_dispatch_pending(display);
    }
    wl_display_flush(display);
    pollfd pfd {wl_display_get_fd(display), POLLIN, 0};
    if (::poll(&pfd, 1, 0) > 0) {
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
    if (dmabuf) zwp_linux_dmabuf_v1_destroy(dmabuf);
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

uint32_t *WaylandVideo::begin_frame(unsigned width, unsigned height, bool aspect_4x3,
                                    unsigned &stride)
{
    if (!impl_ || impl_->closed || width == 0 || height == 0) return nullptr;
    Impl &w = *impl_;
    w.pump();
    if (w.closed) return nullptr;

    // The bars are part of the buffer: a single fullscreen buffer is what the
    // desktop can hand to the display hardware as is.
    unsigned total = width;
    if (aspect_4x3 && w.width * 3 > w.height * 4) {
        total = static_cast<unsigned>(static_cast<uint64_t>(width) * w.width * 3 / (w.height * 4u));
        total = std::max(width, total & ~1u);
    }
    if (total != w.frame_w || height != w.frame_h || width != w.picture_w) {
        w.destroy_frames();
        for (Impl::Buffer &frame : w.frames) {
            if (!w.create_frame(frame, total, height)) {
                w.destroy_frames();
                return nullptr;
            }
        }
        w.frame_w = total;
        w.frame_h = height;
        w.picture_w = width;
        std::cout << "wayland: " << total << "x" << height << " frames in "
                  << (w.frames[0].dma_fd >= 0 ? "DMA" : "shared") << " memory\n";
    }
    for (Impl::Buffer &frame : w.frames) {
        if (!frame.busy) {
            w.current = &frame;
            frame.sync(DMA_BUF_SYNC_START);
            stride = frame.stride;
            return frame.pixels + (total - width) / 2;
        }
    }
    return nullptr;
}

void WaylandVideo::end_frame()
{
    if (!impl_ || !impl_->current) return;
    Impl &w = *impl_;
    w.current->sync(DMA_BUF_SYNC_END);
    wp_viewport_set_destination(w.window_viewport, w.width, w.height);
    wl_surface_attach(w.window, w.current->proxy, 0, 0);
    wl_surface_damage(w.window, 0, 0, INT32_MAX, INT32_MAX);
    wl_surface_commit(w.window);
    w.current->busy = true;
    w.current = nullptr;
    wl_display_flush(w.display);
}

void WaylandVideo::poll() { if (impl_ && !impl_->closed) impl_->pump(); }
bool WaylandVideo::closed() const { return impl_ && impl_->closed; }
bool WaylandVideo::output_lost() const { return impl_ && impl_->output_lost; }
unsigned WaylandVideo::width() const { return impl_ ? static_cast<unsigned>(impl_->width) : 0; }
unsigned WaylandVideo::height() const { return impl_ ? static_cast<unsigned>(impl_->height) : 0; }

#else

struct WaylandVideo::Impl {};
WaylandVideo::WaylandVideo() = default;
WaylandVideo::~WaylandVideo() = default;
bool WaylandVideo::init() { return false; }
uint32_t *WaylandVideo::begin_frame(unsigned, unsigned, bool, unsigned &) { return nullptr; }
void WaylandVideo::end_frame() {}
void WaylandVideo::poll() {}
bool WaylandVideo::closed() const { return false; }
bool WaylandVideo::output_lost() const { return false; }
unsigned WaylandVideo::width() const { return 0; }
unsigned WaylandVideo::height() const { return 0; }

#endif
