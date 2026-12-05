#include "nt61scene.h"

#include <limits.h>
#include <new>
#include <string.h>

namespace nt61 {
namespace {

constexpr size_t max_spans = max_windows * max_clip_rects + 1;

bool IsTargetLayoutValid(uint32_t width, uint32_t height,
                         const uint8_t* pixels, size_t pitch) noexcept
{
    if (pixels == nullptr || width == 0 || height == 0 ||
        width > static_cast<uint32_t>(INT32_MAX) ||
        height > static_cast<uint32_t>(INT32_MAX) ||
        width > SIZE_MAX / bytes_per_pixel)
    {
        return false;
    }

    const size_t row_bytes = static_cast<size_t>(width) * bytes_per_pixel;
    return pitch >= row_bytes &&
           (height - 1) <= (SIZE_MAX - row_bytes) / pitch;
}

bool IsEmpty(const Rect& rect) noexcept
{
    return rect.left >= rect.right || rect.top >= rect.bottom;
}

Rect Intersect(const Rect& a, const Rect& b) noexcept
{
    Rect result = {
        a.left > b.left ? a.left : b.left,
        a.top > b.top ? a.top : b.top,
        a.right < b.right ? a.right : b.right,
        a.bottom < b.bottom ? a.bottom : b.bottom
    };
    return result;
}

struct Span
{
    int32_t left;
    int32_t right;
};

bool SubtractSpan(Span* spans, size_t* count,
                  int32_t cut_left, int32_t cut_right) noexcept
{
    Span input[max_spans];
    size_t output = 0;

    /* Una division puede aumentar el numero de entradas. Conservar la entrada
     * evita sobrescribir spans que todavia no se han procesado. */
    memcpy(input, spans, *count * sizeof(input[0]));
    for (size_t index = 0; index < *count; ++index)
    {
        const Span span = input[index];
        const int32_t left = span.left > cut_left ? span.left : cut_left;
        const int32_t right = span.right < cut_right ? span.right : cut_right;

        if (left >= right)
        {
            if (output >= max_spans)
                return false;
            spans[output++] = span;
            continue;
        }
        if (span.left < left)
        {
            if (output >= max_spans)
                return false;
            spans[output++] = { span.left, left };
        }
        if (right < span.right)
        {
            if (output >= max_spans)
                return false;
            spans[output++] = { right, span.right };
        }
    }
    *count = output;
    return true;
}

bool CanDrawWindow(const WindowContext& window) noexcept
{
    if (!window.visible || window.iconic || !window.surface.valid)
        return false;
    if (window.expected_sequence != 0 &&
        window.surface.sequence != window.expected_sequence)
    {
        return false;
    }
    return !IsEmpty(window.content_bounds);
}

} // namespace

RedirectedSurface::RedirectedSurface() noexcept
    : pixels(nullptr), width(0), height(0), pitch(0), capacity(0),
      sequence(0), valid(false)
{
}

RedirectedSurface::~RedirectedSurface()
{
    Reset();
}

void RedirectedSurface::Invalidate() noexcept
{
    valid = false;
}

void RedirectedSurface::Reset() noexcept
{
    delete[] pixels;
    pixels = nullptr;
    width = 0;
    height = 0;
    pitch = 0;
    capacity = 0;
    sequence = 0;
    valid = false;
}

bool RedirectedSurface::Publish(const SurfaceView& source,
                                uint64_t new_sequence) noexcept
{
    if (source.pixels == nullptr || source.width == 0 || source.height == 0 ||
        new_sequence == 0 || source.width > SIZE_MAX / bytes_per_pixel)
    {
        return false;
    }

    const size_t row_bytes = static_cast<size_t>(source.width) * bytes_per_pixel;
    if (source.pitch < row_bytes ||
        source.height > SIZE_MAX / row_bytes ||
        (source.height - 1) > (SIZE_MAX - row_bytes) / source.pitch)
    {
        return false;
    }

    const size_t required = row_bytes * source.height;
    uint8_t* destination = pixels;
    if (required > capacity)
    {
        destination = new (std::nothrow) uint8_t[required];
        if (destination == nullptr)
            return false;
    }

    for (uint32_t row = 0; row < source.height; ++row)
    {
        memmove(destination + static_cast<size_t>(row) * row_bytes,
                source.pixels + static_cast<size_t>(row) * source.pitch,
                row_bytes);
    }

    if (destination != pixels)
        delete[] pixels;
    pixels = destination;
    width = source.width;
    height = source.height;
    pitch = row_bytes;
    capacity = required > capacity ? required : capacity;
    sequence = new_sequence;
    valid = true;
    return true;
}

WindowContext::WindowContext() noexcept
    : id(0), content_bounds{ 0, 0, 0, 0 }, clip_rects{}, clip_count(0),
      expected_sequence(0), visible(false), iconic(false), opaque(true)
{
}

void WindowContext::Reset(uint32_t new_id) noexcept
{
    id = new_id;
    content_bounds = { 0, 0, 0, 0 };
    clip_count = 0;
    expected_sequence = 0;
    surface.Reset();
    visible = false;
    iconic = false;
    opaque = true;
}

WindowManager::WindowManager() noexcept
    : order{}, window_count(0)
{
}

WindowContext* WindowManager::FindWindow(uint32_t id) noexcept
{
    for (size_t index = 0; index < max_windows; ++index)
    {
        if (windows[index].id == id && id != 0)
            return &windows[index];
    }
    return nullptr;
}

const WindowContext* WindowManager::FindWindow(uint32_t id) const noexcept
{
    for (size_t index = 0; index < max_windows; ++index)
    {
        if (windows[index].id == id && id != 0)
            return &windows[index];
    }
    return nullptr;
}

WindowContext* WindowManager::AddWindow(uint32_t id) noexcept
{
    if (id == 0 || FindWindow(id) != nullptr)
        return nullptr;

    for (size_t index = 0; index < max_windows; ++index)
    {
        if (windows[index].id == 0)
        {
            windows[index].Reset(id);
            windows[index].visible = true;
            order[window_count++] = id;
            return &windows[index];
        }
    }
    return nullptr;
}

const WindowContext* WindowManager::WindowAt(size_t order_index) const noexcept
{
    if (order_index >= window_count)
        return nullptr;
    return FindWindow(order[order_index]);
}

bool WindowManager::RemoveWindow(uint32_t id) noexcept
{
    WindowContext* window = FindWindow(id);
    if (window == nullptr)
        return false;

    window->Reset();
    for (size_t index = 0; index < window_count; ++index)
    {
        if (order[index] == id)
        {
            for (size_t move = index + 1; move < window_count; ++move)
                order[move - 1] = order[move];
            --window_count;
            break;
        }
    }
    return true;
}

bool WindowManager::SetZOrder(const uint32_t* top_to_bottom,
                              size_t count) noexcept
{
    if (count == 0)
    {
        for (size_t index = 0; index < max_windows; ++index)
            windows[index].Reset();
        memset(order, 0, sizeof(order));
        window_count = 0;
        return true;
    }
    if (top_to_bottom == nullptr || count != window_count)
        return false;

    for (size_t index = 0; index < count; ++index)
    {
        if (FindWindow(top_to_bottom[index]) == nullptr)
            return false;
        for (size_t other = index + 1; other < count; ++other)
        {
            if (top_to_bottom[index] == top_to_bottom[other])
                return false;
        }
    }
    for (size_t index = 0; index < count; ++index)
        order[index] = top_to_bottom[index];
    return true;
}

MemoryDesktopTarget::MemoryDesktopTarget() noexcept
    : pixels(nullptr), width(0), height(0), pitch(0), present_count(0),
      available(false)
{
}

bool MemoryDesktopTarget::Initialize(uint32_t new_width, uint32_t new_height,
                                     uint8_t* new_pixels,
                                     size_t new_pitch) noexcept
{
    pixels = new_pixels;
    width = new_width;
    height = new_height;
    pitch = new_pitch;
    present_count = 0;
    available = IsTargetLayoutValid(width, height, pixels, pitch);
    return available;
}

void MemoryDesktopTarget::SetAvailable(bool new_available) noexcept
{
    available = new_available && IsTargetLayoutValid(width, height, pixels, pitch);
}

bool MemoryDesktopTarget::Clear(uint32_t color) noexcept
{
    if (!available)
        return false;

    for (uint32_t y = 0; y < height; ++y)
    {
        uint8_t* row = pixels + static_cast<size_t>(y) * pitch;
        for (uint32_t x = 0; x < width; ++x)
            memcpy(row + static_cast<size_t>(x) * bytes_per_pixel,
                   &color, sizeof(color));
    }
    return true;
}

bool MemoryDesktopTarget::WriteSpan(int32_t x, int32_t y, uint32_t span_width,
                                    const uint8_t* source) noexcept
{
    if (!available || source == nullptr || x < 0 || y < 0 || span_width == 0)
        return false;
    if (static_cast<uint32_t>(x) > width ||
        span_width > width - static_cast<uint32_t>(x) ||
        static_cast<uint32_t>(y) >= height)
    {
        return false;
    }

    uint8_t* destination = pixels + static_cast<size_t>(y) * pitch +
                           static_cast<size_t>(x) * bytes_per_pixel;
    memcpy(destination, source,
           static_cast<size_t>(span_width) * bytes_per_pixel);
    return true;
}

bool MemoryDesktopTarget::Present() noexcept
{
    if (!available)
        return false;
    ++present_count;
    return true;
}

bool Composition::Compose(const WindowManager& manager,
                          MemoryDesktopTarget& target,
                          uint32_t background) noexcept
{
    if (!target.Clear(background))
        return false;

    const Rect screen = { 0, 0,
                          static_cast<int32_t>(target.width),
                          static_cast<int32_t>(target.height) };

    for (size_t order_index = 0; order_index < manager.window_count; ++order_index)
    {
        const WindowContext* window = manager.WindowAt(order_index);
        if (window == nullptr)
            return false;
        if (window->clip_count > max_clip_rects || !window->opaque)
            return false; /* Blending queda fuera de la vertical slice opaca. */
        if (!CanDrawWindow(*window))
            continue;

        const size_t clip_count = window->clip_count != 0 ? window->clip_count : 1;
        for (size_t clip_index = 0; clip_index < clip_count; ++clip_index)
        {
            const Rect clip = window->clip_count != 0 ?
                              window->clip_rects[clip_index] :
                              window->content_bounds;
            const Rect area = Intersect(Intersect(window->content_bounds, clip), screen);
            if (IsEmpty(area))
                continue;

            for (int32_t y = area.top; y < area.bottom; ++y)
            {
                Span spans[max_spans] = { { area.left, area.right } };
                size_t span_count = 1;

                for (size_t above = 0; above < order_index; ++above)
                {
                    const WindowContext* occluder = manager.WindowAt(above);
                    if (occluder == nullptr || occluder->clip_count > max_clip_rects)
                        return false;
                    if (!occluder->visible || occluder->iconic ||
                        !occluder->opaque || IsEmpty(occluder->content_bounds))
                    {
                        continue;
                    }

                    const size_t occluder_clip_count =
                        occluder->clip_count != 0 ? occluder->clip_count : 1;
                    for (size_t clip = 0; clip < occluder_clip_count; ++clip)
                    {
                        const Rect occluder_clip = occluder->clip_count != 0 ?
                                                   occluder->clip_rects[clip] :
                                                   occluder->content_bounds;
                        const Rect occluder_area =
                            Intersect(occluder->content_bounds, occluder_clip);
                        if (y < occluder_area.top || y >= occluder_area.bottom)
                            continue;
                        if (!SubtractSpan(spans, &span_count,
                                          occluder_area.left,
                                          occluder_area.right))
                        {
                            return false;
                        }
                    }
                    if (span_count == 0)
                        break;
                }

                for (size_t span_index = 0; span_index < span_count; ++span_index)
                {
                    const Span span = spans[span_index];
                    const int64_t source_x64 =
                        static_cast<int64_t>(span.left) - window->content_bounds.left;
                    const int64_t source_y64 =
                        static_cast<int64_t>(y) - window->content_bounds.top;
                    const uint32_t span_width =
                        static_cast<uint32_t>(span.right - span.left);

                    if (source_x64 < 0 || source_y64 < 0 ||
                        static_cast<uint64_t>(source_x64) > window->surface.width ||
                        static_cast<uint64_t>(source_y64) >= window->surface.height)
                    {
                        return false;
                    }
                    const uint32_t source_x = static_cast<uint32_t>(source_x64);
                    const uint32_t source_y = static_cast<uint32_t>(source_y64);
                    if (span_width > window->surface.width - source_x)
                        return false;
                    const uint8_t* source = window->surface.pixels +
                        static_cast<size_t>(source_y) * window->surface.pitch +
                        static_cast<size_t>(source_x) * bytes_per_pixel;
                    if (!target.WriteSpan(span.left, y, span_width, source))
                        return false;
                }
            }
        }
    }

    return target.Present();
}

} // namespace nt61
