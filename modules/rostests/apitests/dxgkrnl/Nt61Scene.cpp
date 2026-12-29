/*
 * CPU golden tests for the reduced NT6.1 scene (phase 0/phase 1).
 * No USER32, dxgkrnl, D3D or Windows types are required.
 */
#include "nt61scene.h"

#include <stdio.h>
#include <string.h>

namespace {

constexpr uint32_t kBackground = 0x00203060;
constexpr uint32_t kRed = 0x00ff0000;
constexpr uint32_t kGreen = 0x0000ff00;
constexpr uint32_t kBlue = 0x000000ff;
constexpr uint32_t kWhite = 0x00ffffff;
constexpr uint32_t kTargetWidth = 16;
constexpr uint32_t kTargetHeight = 8;

uint32_t g_target_pixels[kTargetWidth * kTargetHeight];

#define CHECK(condition)                                                        \
    do                                                                          \
    {                                                                           \
        if (!(condition))                                                       \
        {                                                                       \
            printf("    fallo en linea %u: %s\n", __LINE__, #condition);       \
            return false;                                                       \
        }                                                                       \
    } while (0)

nt61::Rect MakeRect(int32_t left, int32_t top, int32_t right, int32_t bottom)
{
    nt61::Rect rect = { left, top, right, bottom };
    return rect;
}

nt61::WindowContext* AddWindow(
    nt61::WindowManager& manager,
    uint32_t id,
    const nt61::Rect& bounds)
{
    nt61::WindowContext* window = manager.AddWindow(id);
    if (window != nullptr)
        window->content_bounds = bounds;
    return window;
}

bool PublishSolid(
    nt61::WindowContext* window,
    uint32_t width,
    uint32_t height,
    uint32_t color,
    uint64_t sequence)
{
    uint32_t pixels[64] = {};

    if (window == nullptr || width == 0 || height == 0 ||
        width * height > sizeof(pixels) / sizeof(pixels[0]))
    {
        return false;
    }
    for (uint32_t index = 0; index < width * height; ++index)
        pixels[index] = color;

    const nt61::SurfaceView view = {
        reinterpret_cast<const uint8_t*>(pixels), width, height, width * 4
    };
    return window->surface.Publish(view, sequence);
}

bool PublishGradient(nt61::WindowContext* window, uint32_t width, uint32_t height)
{
    uint32_t pixels[64] = {};

    if (window == nullptr || width * height > sizeof(pixels) / sizeof(pixels[0]))
        return false;
    for (uint32_t index = 0; index < width * height; ++index)
        pixels[index] = 0x10000 + index;

    const nt61::SurfaceView view = {
        reinterpret_cast<const uint8_t*>(pixels), width, height, width * 4
    };
    return window->surface.Publish(view, 1);
}

uint32_t TargetPixel(const nt61::MemoryDesktopTarget& target, uint32_t x, uint32_t y)
{
    const uint8_t* row = target.pixels + y * target.pitch;
    uint32_t pixel = 0;
    memcpy(&pixel, row + x * 4, sizeof(pixel));
    return pixel;
}

bool FullOcclusionRespectsZOrder()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* bottom = AddWindow(manager, 1, MakeRect(0, 0, 4, 4));
    nt61::WindowContext* top = AddWindow(manager, 2, MakeRect(0, 0, 4, 4));
    const uint32_t bottom_first[] = { 2, 1 };
    const uint32_t top_first[] = { 1, 2 };

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(bottom, 4, 4, kRed, 1));
    CHECK(PublishSolid(top, 4, 4, kBlue, 1));
    CHECK(manager.SetZOrder(bottom_first, 2));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kBlue);
    CHECK(manager.SetZOrder(top_first, 2));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kRed);
    CHECK(target.present_count == 2);
    return true;
}

bool PartialOverlapOnlyChangesVisiblePixels()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* a = AddWindow(manager, 1, MakeRect(1, 1, 4, 4));
    nt61::WindowContext* b = AddWindow(manager, 2, MakeRect(3, 3, 6, 6));
    const uint32_t order[] = { 1, 2 };

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(a, 3, 3, kRed, 1));
    CHECK(PublishSolid(b, 3, 3, kBlue, 1));
    CHECK(manager.SetZOrder(order, 2));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 1, 1) == kRed);
    CHECK(TargetPixel(target, 3, 3) == kRed);
    CHECK(TargetPixel(target, 4, 4) == kBlue);
    CHECK(TargetPixel(target, 5, 5) == kBlue);
    CHECK(TargetPixel(target, 7, 7) == kBackground);
    return true;
}

bool NegativeOriginUsesCorrectSourcePixels()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(-2, -2, 2, 2));

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishGradient(window, 4, 4));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == 0x10000 + 10);
    CHECK(TargetPixel(target, 1, 0) == 0x10000 + 11);
    CHECK(TargetPixel(target, 0, 1) == 0x10000 + 14);
    CHECK(TargetPixel(target, 1, 1) == 0x10000 + 15);
    CHECK(TargetPixel(target, 2, 2) == kBackground);
    return true;
}

bool NonRectangularClipIsPreserved()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(0, 0, 8, 4));

    CHECK(window != nullptr);
    window->clip_rects[0] = MakeRect(0, 0, 2, 4);
    window->clip_rects[1] = MakeRect(4, 0, 8, 4);
    window->clip_count = 2;
    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(window, 8, 4, kWhite, 1));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kWhite);
    CHECK(TargetPixel(target, 2, 0) == kBackground);
    CHECK(TargetPixel(target, 3, 3) == kBackground);
    CHECK(TargetPixel(target, 4, 3) == kWhite);
    return true;
}

bool RemoveRevealsWindowBelow()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* bottom = AddWindow(manager, 1, MakeRect(0, 0, 4, 4));
    nt61::WindowContext* top = AddWindow(manager, 2, MakeRect(0, 0, 4, 4));
    const uint32_t order[] = { 2, 1 };

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(bottom, 4, 4, kBlue, 1));
    CHECK(PublishSolid(top, 4, 4, kRed, 1));
    CHECK(manager.SetZOrder(order, 2));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kRed);
    CHECK(manager.RemoveWindow(2));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kBlue);
    CHECK(manager.RemoveWindow(2) == false);
    return true;
}

bool ResizePublishesNewSnapshot()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(0, 0, 2, 2));

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(window, 2, 2, kRed, 1));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 1, 1) == kRed);
    window->content_bounds = MakeRect(0, 0, 3, 1);
    window->expected_sequence = 2;
    CHECK(PublishSolid(window, 3, 1, kGreen, 2));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 2, 0) == kGreen);
    CHECK(TargetPixel(target, 1, 1) == kBackground);
    return true;
}

bool StaleSequenceIsNotComposited()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(0, 0, 2, 2));

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(window, 2, 2, kRed, 1));
    window->expected_sequence = 2;
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kBackground);
    return true;
}

bool InvalidatedSurfaceIsNotComposited()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(0, 0, 2, 2));

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(window, 2, 2, kRed, 1));
    window->surface.Invalidate();
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kBackground);
    return true;
}

bool InvalidUpdateKeepsLastKnownGood()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(0, 0, 2, 2));
    uint32_t replacement = kBlue;
    const nt61::SurfaceView invalid = {
        reinterpret_cast<const uint8_t*>(&replacement), 2, 2, 1
    };

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(window, 2, 2, kRed, 1));
    CHECK(window->surface.Publish(invalid, 2) == false);
    CHECK(window->surface.sequence == 1);
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kRed);
    CHECK(TargetPixel(target, 1, 1) == kRed);
    return true;
}

bool UnavailableTargetDoesNotPresent()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    target.SetAvailable(false);
    CHECK(composition.Compose(manager, target, kBackground) == false);
    CHECK(target.present_count == 0);
    target.SetAvailable(true);
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(target.present_count == 1);
    return true;
}

bool DegenerateGeometryAndDuplicateWindowsAreRejected()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(4, 4, 4, 8));

    CHECK(window != nullptr);
    CHECK(manager.AddWindow(1) == nullptr);
    CHECK(PublishSolid(window, 0, 2, kRed, 1) == false);
    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 4, 4) == kBackground);
    return true;
}

bool ZOrderValidationRejectsDuplicatesAndUnknownIds()
{
    nt61::WindowManager manager;
    const uint32_t duplicates[] = { 1, 1 };
    const uint32_t unknown[] = { 1, 99 };

    CHECK(AddWindow(manager, 1, MakeRect(0, 0, 2, 2)) != nullptr);
    CHECK(AddWindow(manager, 2, MakeRect(0, 0, 2, 2)) != nullptr);
    CHECK(manager.SetZOrder(duplicates, 2) == false);
    CHECK(manager.SetZOrder(unknown, 2) == false);
    CHECK(manager.SetZOrder(nullptr, 0));
    CHECK(manager.window_count == 0);
    CHECK(manager.FindWindow(1) == nullptr);
    CHECK(manager.FindWindow(2) == nullptr);
    CHECK(manager.AddWindow(1) != nullptr);
    return true;
}

bool ManyOccludersDoNotDropRemainingSpans()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* base = AddWindow(manager, 1, MakeRect(0, 0, 16, 1));
    uint32_t order[9] = {};

    CHECK(PublishSolid(base, 16, 1, kRed, 1));
    order[8] = 1;
    for (uint32_t index = 0; index < 8; ++index)
    {
        const uint32_t id = 2 + index;
        nt61::WindowContext* occluder = AddWindow(
            manager, id, MakeRect(static_cast<int32_t>(index * 2), 0,
                                  static_cast<int32_t>(index * 2 + 1), 1));
        CHECK(PublishSolid(occluder, 1, 1, kBlue, 1));
        order[index] = id;
    }
    CHECK(manager.SetZOrder(order, 9));
    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(composition.Compose(manager, target, kBackground));
    for (uint32_t x = 0; x < 16; ++x)
        CHECK(TargetPixel(target, x, 0) == ((x & 1) ? kRed : kBlue));
    return true;
}

bool DisjointSpansSurviveOutOfOrderOccluders()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* base = AddWindow(manager, 1, MakeRect(0, 0, 10, 1));
    nt61::WindowContext* middle = AddWindow(manager, 2, MakeRect(4, 0, 6, 1));
    nt61::WindowContext* left = AddWindow(manager, 3, MakeRect(0, 0, 1, 1));
    nt61::WindowContext* inner = AddWindow(manager, 4, MakeRect(2, 0, 3, 1));
    const uint32_t order[] = { 2, 3, 4, 1 };

    CHECK(PublishSolid(base, 10, 1, kWhite, 1));
    CHECK(PublishSolid(middle, 2, 1, kBlue, 1));
    CHECK(PublishSolid(left, 1, 1, kBlue, 1));
    CHECK(PublishSolid(inner, 1, 1, kBlue, 1));
    CHECK(manager.SetZOrder(order, 4));
    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 1, 0) == kWhite);
    CHECK(TargetPixel(target, 3, 0) == kWhite);
    CHECK(TargetPixel(target, 6, 0) == kWhite);
    CHECK(TargetPixel(target, 9, 0) == kWhite);
    return true;
}

bool TargetPitchIsRespected()
{
    uint32_t storage[20];
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(0, 0, 2, 2));

    for (size_t index = 0; index < sizeof(storage) / sizeof(storage[0]); ++index)
        storage[index] = 0xdeadbeef;
    CHECK(target.Initialize(2, 2, reinterpret_cast<uint8_t*>(storage), 20));
    CHECK(PublishSolid(window, 2, 2, kGreen, 1));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(storage[0] == kGreen && storage[1] == kGreen);
    CHECK(storage[5] == kGreen && storage[6] == kGreen);
    CHECK(storage[2] == 0xdeadbeef && storage[3] == 0xdeadbeef);
    CHECK(storage[4] == 0xdeadbeef && storage[7] == 0xdeadbeef);
    return true;
}

bool CompletelyOffscreenAndInvisibleWindowsAreSkipped()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* outside = AddWindow(manager, 1, MakeRect(-4, 0, 0, 4));
    nt61::WindowContext* invisible = AddWindow(manager, 2, MakeRect(0, 0, 4, 4));

    CHECK(PublishSolid(outside, 4, 4, kRed, 1));
    CHECK(PublishSolid(invisible, 4, 4, kBlue, 1));
    invisible->visible = false;
    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kBackground);
    return true;
}

bool InvalidArgumentsFailClosed()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::MemoryDesktopTarget uninitialized;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(manager, 1, MakeRect(0, 0, 2, 2));
    uint32_t pixel = kRed;
    const nt61::SurfaceView null_view = { nullptr, 1, 1, 4 };
    const nt61::SurfaceView valid_view = {
        reinterpret_cast<const uint8_t*>(&pixel), 1, 1, 4
    };

    uninitialized.SetAvailable(true);
    CHECK(uninitialized.available == false);
    CHECK(uninitialized.Clear(kBackground) == false);
    CHECK(manager.AddWindow(0) == nullptr);
    CHECK(manager.FindWindow(0) == nullptr);
    CHECK(manager.WindowAt(manager.window_count) == nullptr);
    CHECK(manager.SetZOrder(nullptr, 1) == false);
    CHECK(window != nullptr);
    CHECK(window->surface.Publish(null_view, 1) == false);
    CHECK(window->surface.Publish(valid_view, 0) == false);
    CHECK(target.Initialize(0, 0, nullptr, 0) == false);
    CHECK(target.Clear(kBackground) == false);
    CHECK(target.Present() == false);
    CHECK(target.Initialize(2, 2, reinterpret_cast<uint8_t*>(g_target_pixels), 8));
    CHECK(target.WriteSpan(-1, 0, 1, nullptr) == false);
    CHECK(target.WriteSpan(0, 0, 0, nullptr) == false);
    CHECK(target.WriteSpan(1, 0, 2, reinterpret_cast<const uint8_t*>(&pixel)) == false);
    window->iconic = true;
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kBackground);
    window->iconic = false;
    window->clip_count = nt61::max_clip_rects + 1;
    CHECK(composition.Compose(manager, target, kBackground) == false);
    return true;
}

bool TargetRejectsOverflowingLayout()
{
    uint32_t storage[4] = {};
    nt61::MemoryDesktopTarget target;

    CHECK(target.Initialize(1, 2, reinterpret_cast<uint8_t*>(storage), SIZE_MAX) == false);
    target.SetAvailable(true);
    CHECK(target.available == false);
    CHECK(target.Initialize(static_cast<uint32_t>(INT32_MAX) + 1, 1,
                            reinterpret_cast<uint8_t*>(storage), 4) == false);
    CHECK(target.Initialize(1, static_cast<uint32_t>(INT32_MAX) + 1,
                            reinterpret_cast<uint8_t*>(storage), 4) == false);
    return true;
}

bool ExtremeNegativeOriginDoesNotOverflow()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* window = AddWindow(
        manager, 1, MakeRect(INT32_MIN, INT32_MIN, 1, 1));

    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(PublishSolid(window, 1, 1, kRed, 1));
    CHECK(composition.Compose(manager, target, kBackground) == false);
    CHECK(target.present_count == 0);
    return true;
}

bool OccluderClipLetsLowerWindowShowThrough()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* lower = AddWindow(manager, 1, MakeRect(0, 0, 4, 1));
    nt61::WindowContext* upper = AddWindow(manager, 2, MakeRect(0, 0, 4, 1));
    const uint32_t order[] = { 2, 1 };

    CHECK(upper != nullptr);
    upper->clip_rects[0] = MakeRect(0, 0, 2, 1);
    upper->clip_count = 1;
    CHECK(PublishSolid(lower, 4, 1, kRed, 1));
    CHECK(PublishSolid(upper, 4, 1, kBlue, 1));
    CHECK(manager.SetZOrder(order, 2));
    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(composition.Compose(manager, target, kBackground));
    CHECK(TargetPixel(target, 0, 0) == kBlue);
    CHECK(TargetPixel(target, 1, 0) == kBlue);
    CHECK(TargetPixel(target, 2, 0) == kRed);
    CHECK(TargetPixel(target, 3, 0) == kRed);
    return true;
}

bool NonOpaqueWindowIsRejected()
{
    nt61::WindowManager manager;
    nt61::MemoryDesktopTarget target;
    nt61::Composition composition;
    nt61::WindowContext* lower = AddWindow(manager, 1, MakeRect(0, 0, 4, 1));
    nt61::WindowContext* upper = AddWindow(manager, 2, MakeRect(0, 0, 4, 1));
    const uint32_t order[] = { 2, 1 };

    CHECK(PublishSolid(lower, 4, 1, kRed, 1));
    CHECK(PublishSolid(upper, 4, 1, kBlue, 1));
    upper->opaque = false;
    CHECK(manager.SetZOrder(order, 2));
    CHECK(target.Initialize(kTargetWidth, kTargetHeight,
                            reinterpret_cast<uint8_t*>(g_target_pixels),
                            kTargetWidth * 4));
    CHECK(composition.Compose(manager, target, kBackground) == false);
    CHECK(target.present_count == 0);
    return true;
}

bool ManagerCapacityIsBounded()
{
    nt61::WindowManager manager;

    for (uint32_t id = 1; id <= nt61::max_windows; ++id)
        CHECK(manager.AddWindow(id) != nullptr);
    CHECK(manager.AddWindow(nt61::max_windows + 1) == nullptr);
    return true;
}

struct TestCase
{
    const char* name;
    bool (*run)();
};

const TestCase kTests[] = {
    { "oclusion total y z-order", FullOcclusionRespectsZOrder },
    { "solape parcial", PartialOverlapOnlyChangesVisiblePixels },
    { "origen negativo", NegativeOriginUsesCorrectSourcePixels },
    { "clip no rectangular", NonRectangularClipIsPreserved },
    { "cierre revela la ventana inferior", RemoveRevealsWindowBelow },
    { "resize publica un snapshot nuevo", ResizePublishesNewSnapshot },
    { "secuencia antigua", StaleSequenceIsNotComposited },
    { "superficie invalidada", InvalidatedSurfaceIsNotComposited },
    { "update invalido conserva last-known-good", InvalidUpdateKeepsLastKnownGood },
    { "target no disponible", UnavailableTargetDoesNotPresent },
    { "geometria degenerada y HWND duplicado", DegenerateGeometryAndDuplicateWindowsAreRejected },
    { "z-order duplicado o desconocido", ZOrderValidationRejectsDuplicatesAndUnknownIds },
    { "muchas oclusiones por scanline", ManyOccludersDoNotDropRemainingSpans },
    { "spans disjuntos con oclusiones desordenadas", DisjointSpansSurviveOutOfOrderOccluders },
    { "pitch del target", TargetPitchIsRespected },
    { "fuera de pantalla e invisible", CompletelyOffscreenAndInvisibleWindowsAreSkipped },
    { "argumentos invalidos fallan cerrados", InvalidArgumentsFailClosed },
    { "layout del target sin overflow", TargetRejectsOverflowingLayout },
    { "origen INT32_MIN sin overflow signed", ExtremeNegativeOriginDoesNotOverflow },
    { "clip del oclusor deja visible la ventana inferior", OccluderClipLetsLowerWindowShowThrough },
    { "ventana no opaca rechazada", NonOpaqueWindowIsRejected },
    { "capacidad acotada del manager", ManagerCapacityIsBounded },
};

} // namespace

int main()
{
    unsigned failures = 0;

    printf("nt61scene: %u pruebas CPU\n",
           static_cast<unsigned>(sizeof(kTests) / sizeof(kTests[0])));
    for (size_t index = 0; index < sizeof(kTests) / sizeof(kTests[0]); ++index)
    {
        const bool passed = kTests[index].run();
        printf("  [%s] %s\n", passed ? "OK" : "FAIL", kTests[index].name);
        if (!passed)
            ++failures;
    }
    printf("nt61scene: %u OK, %u FAIL\n",
           static_cast<unsigned>(sizeof(kTests) / sizeof(kTests[0])) - failures,
           failures);
    return failures == 0 ? 0 : 1;
}
