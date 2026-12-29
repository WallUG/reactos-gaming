#include "nt61engine_c.h"
#include "nt61scene.h"

#include <new>
#include <string.h>

struct _Nt61Engine
{
    _Nt61Engine() noexcept : sequence(0) {}

    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    uint64_t sequence;
};

namespace {

nt61::Rect ConvertRect(const Nt61Rect& source) noexcept
{
    const nt61::Rect result = {
        source.left, source.top, source.right, source.bottom
    };
    return result;
}

bool ContainsId(const Nt61TopologyEntry* entries, size_t count, uint32_t id) noexcept
{
    for (size_t index = 0; index < count; ++index)
    {
        if (entries[index].id == id)
            return true;
    }
    return false;
}

} // namespace

Nt61Engine* Nt61EngineCreate(
    uint32_t width,
    uint32_t height,
    uint8_t* scene_pixels,
    size_t scene_pitch)
{
    Nt61Engine* engine = new (std::nothrow) Nt61Engine;
    if (engine == nullptr)
        return nullptr;
    if (!engine->target.Initialize(width, height, scene_pixels, scene_pitch))
    {
        delete engine;
        return nullptr;
    }
    return engine;
}

void Nt61EngineDestroy(Nt61Engine* engine)
{
    delete engine;
}

int Nt61EngineUpdateTopology(
    Nt61Engine* engine,
    const Nt61TopologyEntry* top_to_bottom,
    size_t count)
{
    uint32_t order[nt61::max_windows];

    if (engine == nullptr || count > nt61::max_windows ||
        (count != 0 && top_to_bottom == nullptr))
    {
        return 0;
    }

    /* Validate the whole input before removing any existing context. */
    for (size_t index = 0; index < count; ++index)
    {
        const Nt61TopologyEntry& entry = top_to_bottom[index];
        if (entry.id == 0 || entry.clip_count > nt61::max_clip_rects)
            return 0;
        for (size_t other = index + 1; other < count; ++other)
        {
            if (entry.id == top_to_bottom[other].id)
                return 0;
        }
    }

    for (size_t index = 0; index < nt61::max_windows; ++index)
    {
        const uint32_t id = engine->manager.windows[index].id;
        if (id != 0 && !ContainsId(top_to_bottom, count, id))
            engine->manager.RemoveWindow(id);
    }

    for (size_t index = 0; index < count; ++index)
    {
        const Nt61TopologyEntry& entry = top_to_bottom[index];
        nt61::WindowContext* window = engine->manager.FindWindow(entry.id);
        if (window == nullptr)
            window = engine->manager.AddWindow(entry.id);
        if (window == nullptr)
            return 0;

        window->content_bounds = ConvertRect(entry.content_bounds);
        window->visible = entry.visible != 0;
        window->iconic = entry.iconic != 0;
        window->opaque = true;
        window->clip_count = entry.clip_count;
        for (size_t clip = 0; clip < entry.clip_count; ++clip)
            window->clip_rects[clip] = ConvertRect(entry.clip_rects[clip]);
        order[index] = entry.id;
    }

    return engine->manager.SetZOrder(order, count) ? 1 : 0;
}

int Nt61EngineHasWindow(const Nt61Engine* engine, uint32_t id)
{
    return engine != nullptr && engine->manager.FindWindow(id) != nullptr;
}

int Nt61EnginePublish(
    Nt61Engine* engine,
    uint32_t id,
    const Nt61SurfaceView* source,
    uint64_t sequence)
{
    if (engine == nullptr || source == nullptr)
        return 0;

    nt61::WindowContext* window = engine->manager.FindWindow(id);
    if (window == nullptr)
        return 0;

    const nt61::SurfaceView view = {
        source->pixels, source->width, source->height, source->pitch
    };
    if (!window->surface.Publish(view, sequence))
        return 0;
    window->expected_sequence = sequence;
    return 1;
}

int Nt61EngineCompose(
    Nt61Engine* engine,
    uint32_t background,
    uint64_t* composed_sequence)
{
    if (engine == nullptr ||
        !engine->composition.Compose(engine->manager, engine->target, background))
    {
        return 0;
    }

    ++engine->sequence;
    if (composed_sequence != nullptr)
        *composed_sequence = engine->sequence;
    return 1;
}
