/*
 * Reduced NT6.1 scene: window contexts, owned snapshots, composition and a
 * memory render target. No USER32, dxgkrnl, D3D or Windows ABI is required.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace nt61 {

constexpr size_t max_windows = 16;
constexpr size_t max_clip_rects = 16;
constexpr uint32_t bytes_per_pixel = 4;

struct Rect
{
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
};

struct SurfaceView
{
    const uint8_t* pixels;
    uint32_t width;
    uint32_t height;
    size_t pitch;
};

class RedirectedSurface
{
public:
    RedirectedSurface() noexcept;
    ~RedirectedSurface();

    RedirectedSurface(const RedirectedSurface&) = delete;
    RedirectedSurface& operator=(const RedirectedSurface&) = delete;
    RedirectedSurface(RedirectedSurface&&) = delete;
    RedirectedSurface& operator=(RedirectedSurface&&) = delete;

    bool Publish(const SurfaceView& source, uint64_t new_sequence) noexcept;
    void Invalidate() noexcept;
    void Reset() noexcept;

    uint8_t* pixels;
    uint32_t width;
    uint32_t height;
    size_t pitch;
    size_t capacity;
    uint64_t sequence;
    bool valid;
};

struct WindowContext
{
    WindowContext() noexcept;
    ~WindowContext() = default;

    WindowContext(const WindowContext&) = delete;
    WindowContext& operator=(const WindowContext&) = delete;
    WindowContext(WindowContext&&) = delete;
    WindowContext& operator=(WindowContext&&) = delete;

    void Reset(uint32_t new_id = 0) noexcept;

    uint32_t id;
    Rect content_bounds;
    Rect clip_rects[max_clip_rects];
    size_t clip_count;
    uint64_t expected_sequence;
    RedirectedSurface surface;
    bool visible;
    bool iconic;
    bool opaque;
};

class WindowManager
{
public:
    WindowManager() noexcept;
    ~WindowManager() = default;

    WindowManager(const WindowManager&) = delete;
    WindowManager& operator=(const WindowManager&) = delete;
    WindowManager(WindowManager&&) = delete;
    WindowManager& operator=(WindowManager&&) = delete;

    WindowContext* AddWindow(uint32_t id) noexcept;
    WindowContext* FindWindow(uint32_t id) noexcept;
    const WindowContext* FindWindow(uint32_t id) const noexcept;
    const WindowContext* WindowAt(size_t order_index) const noexcept;
    bool RemoveWindow(uint32_t id) noexcept;
    bool SetZOrder(const uint32_t* top_to_bottom, size_t count) noexcept;

    WindowContext windows[max_windows];
    uint32_t order[max_windows];
    size_t window_count;
};

class MemoryDesktopTarget
{
public:
    MemoryDesktopTarget() noexcept;
    ~MemoryDesktopTarget() = default;

    MemoryDesktopTarget(const MemoryDesktopTarget&) = delete;
    MemoryDesktopTarget& operator=(const MemoryDesktopTarget&) = delete;
    MemoryDesktopTarget(MemoryDesktopTarget&&) = delete;
    MemoryDesktopTarget& operator=(MemoryDesktopTarget&&) = delete;

    bool Initialize(uint32_t new_width, uint32_t new_height,
                    uint8_t* new_pixels, size_t new_pitch) noexcept;
    void SetAvailable(bool available) noexcept;
    bool Clear(uint32_t color) noexcept;
    bool WriteSpan(int32_t x, int32_t y, uint32_t width,
                   const uint8_t* source) noexcept;
    bool Present() noexcept;

    uint8_t* pixels;
    uint32_t width;
    uint32_t height;
    size_t pitch;
    uint64_t present_count;
    bool available;
};

class Composition
{
public:
    bool Compose(const WindowManager& manager,
                 MemoryDesktopTarget& target,
                 uint32_t background) noexcept;
};

} // namespace nt61
