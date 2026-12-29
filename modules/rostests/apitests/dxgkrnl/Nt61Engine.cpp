/* Phase 2: tests of the real-scene engine boundary, without USER32 or dxgkrnl. */
#include "nt61engine_c.h"

#include <stdio.h>
#include <string.h>

namespace {

constexpr uint32_t kBackground = 0x00203060;
constexpr uint32_t kRed = 0x00ff0000;
constexpr uint32_t kBlue = 0x000000ff;
constexpr uint32_t kWidth = 8;
constexpr uint32_t kHeight = 4;
uint32_t g_scene[kWidth * kHeight];

#define CHECK(condition)                                                        \
    do                                                                          \
    {                                                                           \
        if (!(condition))                                                       \
        {                                                                       \
            printf("    fallo en linea %u: %s\n", __LINE__, #condition);       \
            return false;                                                       \
        }                                                                       \
    } while (0)

Nt61Rect Rect(int32_t left, int32_t top, int32_t right, int32_t bottom)
{
    Nt61Rect rect = { left, top, right, bottom };
    return rect;
}

Nt61TopologyEntry Topology(uint32_t id, const Nt61Rect& bounds)
{
    Nt61TopologyEntry entry = {};
    entry.id = id;
    entry.content_bounds = bounds;
    entry.visible = 1;
    return entry;
}

Nt61SurfaceView Solid(uint32_t* pixels, uint32_t width, uint32_t height, uint32_t color)
{
    for (uint32_t index = 0; index < width * height; ++index)
        pixels[index] = color;
    Nt61SurfaceView view = {
        reinterpret_cast<const uint8_t*>(pixels), width, height, width * 4
    };
    return view;
}

bool PublishesRealSurfaceIntoScene()
{
    Nt61Engine* engine = Nt61EngineCreate(kWidth, kHeight,
        reinterpret_cast<uint8_t*>(g_scene), kWidth * 4);
    Nt61TopologyEntry windows[] = { Topology(1, Rect(1, 1, 3, 3)) };
    uint32_t red[4];
    const Nt61SurfaceView source = Solid(red, 2, 2, kRed);
    uint64_t sequence = 0;

    CHECK(engine != nullptr);
    CHECK(Nt61EngineUpdateTopology(engine, windows, 1));
    CHECK(Nt61EngineHasWindow(engine, 1));
    CHECK(Nt61EnginePublish(engine, 1, &source, 7));
    CHECK(Nt61EngineCompose(engine, kBackground, &sequence));
    CHECK(sequence == 1);
    CHECK(g_scene[1 * kWidth + 1] == kRed);
    CHECK(g_scene[2 * kWidth + 2] == kRed);
    CHECK(g_scene[0] == kBackground);
    Nt61EngineDestroy(engine);
    return true;
}

bool UnknownWindowUsesFallback()
{
    Nt61Engine* engine = Nt61EngineCreate(kWidth, kHeight,
        reinterpret_cast<uint8_t*>(g_scene), kWidth * 4);
    uint32_t red[1];
    const Nt61SurfaceView source = Solid(red, 1, 1, kRed);

    CHECK(engine != nullptr);
    CHECK(Nt61EnginePublish(engine, 99, &source, 1) == false);
    CHECK(Nt61EngineHasWindow(engine, 99) == false);
    Nt61EngineDestroy(engine);
    return true;
}

bool InvalidUpdateKeepsPublishedSnapshot()
{
    Nt61Engine* engine = Nt61EngineCreate(kWidth, kHeight,
        reinterpret_cast<uint8_t*>(g_scene), kWidth * 4);
    Nt61TopologyEntry windows[] = { Topology(1, Rect(0, 0, 2, 2)) };
    uint32_t red[4];
    uint32_t blue[4];
    const Nt61SurfaceView valid = Solid(red, 2, 2, kRed);
    Nt61SurfaceView invalid = Solid(blue, 2, 2, kBlue);
    uint64_t sequence = 0;

    invalid.pitch = 1;
    CHECK(engine != nullptr);
    CHECK(Nt61EngineUpdateTopology(engine, windows, 1));
    CHECK(Nt61EnginePublish(engine, 1, &valid, 3));
    CHECK(Nt61EnginePublish(engine, 1, &invalid, 4) == false);
    CHECK(Nt61EngineCompose(engine, kBackground, &sequence));
    CHECK(g_scene[0] == kRed);
    CHECK(sequence == 1);
    Nt61EngineDestroy(engine);
    return true;
}

bool TopologyRemovalRevealsLowerWindow()
{
    Nt61Engine* engine = Nt61EngineCreate(kWidth, kHeight,
        reinterpret_cast<uint8_t*>(g_scene), kWidth * 4);
    Nt61TopologyEntry initial[] = {
        Topology(2, Rect(0, 0, 2, 2)),
        Topology(1, Rect(0, 0, 2, 2))
    };
    Nt61TopologyEntry remaining[] = { Topology(1, Rect(0, 0, 2, 2)) };
    uint32_t red[4];
    uint32_t blue[4];
    const Nt61SurfaceView red_view = Solid(red, 2, 2, kRed);
    const Nt61SurfaceView blue_view = Solid(blue, 2, 2, kBlue);
    uint64_t sequence = 0;

    CHECK(engine != nullptr);
    CHECK(Nt61EngineUpdateTopology(engine, initial, 2));
    CHECK(Nt61EnginePublish(engine, 1, &red_view, 1));
    CHECK(Nt61EnginePublish(engine, 2, &blue_view, 1));
    CHECK(Nt61EngineCompose(engine, kBackground, &sequence));
    CHECK(g_scene[0] == kBlue);
    CHECK(Nt61EngineUpdateTopology(engine, remaining, 1));
    CHECK(Nt61EngineHasWindow(engine, 2) == false);
    CHECK(Nt61EngineCompose(engine, kBackground, &sequence));
    CHECK(g_scene[0] == kRed);
    CHECK(sequence == 2);
    Nt61EngineDestroy(engine);
    return true;
}

bool TopologyValidationDoesNotPublishPartialInput()
{
    Nt61Engine* engine = Nt61EngineCreate(kWidth, kHeight,
        reinterpret_cast<uint8_t*>(g_scene), kWidth * 4);
    Nt61TopologyEntry duplicates[] = {
        Topology(1, Rect(0, 0, 1, 1)),
        Topology(1, Rect(1, 1, 2, 2))
    };

    CHECK(engine != nullptr);
    CHECK(Nt61EngineUpdateTopology(engine, duplicates, 2) == false);
    CHECK(Nt61EngineHasWindow(engine, 1) == false);
    CHECK(Nt61EngineUpdateTopology(engine, nullptr, 1) == false);
    CHECK(Nt61EngineUpdateTopology(engine, nullptr, 0));
    Nt61EngineDestroy(engine);
    return true;
}

struct TestCase
{
    const char* name;
    bool (*run)();
};

const TestCase kTests[] = {
    { "publica una superficie real en la escena", PublishesRealSurfaceIntoScene },
    { "ventana desconocida usa fallback", UnknownWindowUsesFallback },
    { "update invalido conserva snapshot", InvalidUpdateKeepsPublishedSnapshot },
    { "cierre revela la ventana inferior", TopologyRemovalRevealsLowerWindow },
    { "topologia invalida no publica entrada parcial", TopologyValidationDoesNotPublishPartialInput },
};

} // namespace

int main()
{
    unsigned failures = 0;

    printf("nt61engine: %u pruebas\n",
           static_cast<unsigned>(sizeof(kTests) / sizeof(kTests[0])));
    for (size_t index = 0; index < sizeof(kTests) / sizeof(kTests[0]); ++index)
    {
        const bool passed = kTests[index].run();
        printf("  [%s] %s\n", passed ? "OK" : "FAIL", kTests[index].name);
        if (!passed)
            ++failures;
    }
    printf("nt61engine: %u OK, %u FAIL\n",
           static_cast<unsigned>(sizeof(kTests) / sizeof(kTests[0])) - failures,
           failures);
    return failures == 0 ? 0 : 1;
}
