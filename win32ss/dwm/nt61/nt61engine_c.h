/* C boundary of the reduced NT6.1 engine. No Windows headers or ABI. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _Nt61Rect
{
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} Nt61Rect;

typedef struct _Nt61TopologyEntry
{
    uint32_t id;
    Nt61Rect content_bounds;
    Nt61Rect clip_rects[16];
    uint32_t clip_count;
    uint8_t visible;
    uint8_t iconic;
    uint8_t reserved[2];
} Nt61TopologyEntry;

typedef struct _Nt61SurfaceView
{
    const uint8_t* pixels;
    uint32_t width;
    uint32_t height;
    size_t pitch;
} Nt61SurfaceView;

typedef struct _Nt61Engine Nt61Engine;

Nt61Engine* Nt61EngineCreate(
    uint32_t width,
    uint32_t height,
    uint8_t* scene_pixels,
    size_t scene_pitch);

void Nt61EngineDestroy(Nt61Engine* engine);

int Nt61EngineUpdateTopology(
    Nt61Engine* engine,
    const Nt61TopologyEntry* top_to_bottom,
    size_t count);

int Nt61EngineHasWindow(const Nt61Engine* engine, uint32_t id);

int Nt61EnginePublish(
    Nt61Engine* engine,
    uint32_t id,
    const Nt61SurfaceView* source,
    uint64_t sequence);

int Nt61EngineCompose(
    Nt61Engine* engine,
    uint32_t background,
    uint64_t* composed_sequence);

#ifdef __cplusplus
}
#endif
