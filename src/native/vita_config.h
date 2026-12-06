#pragma once

#include <cstddef>

// Centralized runtime memory, cache, and threading budgets (especially for PS Vita's ~256 MB user RAM).
// Keep docs/ARCHITECTURE.md, docs/HERMES.md, and docs/RESOURCES.md in sync when tuning these values.
namespace mv_config {

constexpr size_t kKiB = 1024;
constexpr size_t kMiB = 1024 * 1024;

// --- PS Vita OS Heap & Stack Partitioning (src/native/main.cpp) ---
// Vita user RAM (~256 MB) is split between Newlib heap, the isolated CanvasPool memblock
// (for Canvas2D/ImageLoader pixel buffers), the isolated Hermes HadesGC memblock
// (+4 MB alignment slack), vitaGL's ram_mempool (~46 MB), eboot.bin (~15 MB), and thread stacks.
constexpr size_t kVitaNewlibHeapBytes      =  68 * kMiB;
constexpr size_t kVitaCanvasPoolBytes      =  36 * kMiB; // Isolated coalescing pool for >=4 KB pixel buffers
constexpr size_t kVitaMainThreadStackBytes =   4 * kMiB;

// Decoded file images this size or larger come off the top of the CanvasPool, everything
// else off the bottom: opposite lifetimes, see docs/RESOURCES.md. 0 = single best-fit arena.
constexpr size_t kPoolSplitBytes           = 256 * kKiB;

// --- Static Hermes HadesGC Pool (src/native/main.cpp, src/native/hermes/runtime.cpp) ---
// Init == Max so HadesGC uses the full reserved pool up front instead of collecting against
// a smaller threshold while the memblock is already committed.
constexpr size_t kHermesSegBytes           =   4 * kMiB;
constexpr size_t kHermesMaxSegs            =  16; // 64 MB usable (+4 MB alignment slack = 68 MB memblock)
constexpr size_t kHermesHeapBytes          = kHermesMaxSegs * kHermesSegBytes;

// --- Canvas2D & ImageLoader (src/native/hermes/runtime.cpp, src/native/gfx/image_loader.cpp) ---
constexpr int    kImageLoaderThreads       =   2;
constexpr size_t kImageLoaderStackBytes    = 256 * kKiB;
constexpr size_t kVitaMaxCanvasCpuBytes    =  24 * kMiB; // Auto-unload file-backed CPU pixels above this cap

// --- GPU Texture Cache (src/native/gfx/renderer.h) ---
#ifdef PLATFORM_VITA
constexpr size_t kMaxVramBytes             =  18 * kMiB; // Leaves headroom for vitaGL + battle audio
#else
constexpr size_t kMaxVramBytes             =  64 * kMiB;
#endif

// --- Audio Mixer & SE Cache (src/native/audio/audio.cpp) ---
constexpr size_t kSeCacheMaxFileBytes      = 256 * kKiB; // Cache small SEs (<= 256 KB); stream larger OGGs
constexpr size_t kMaxActiveSounds          =  24;
#ifdef PLATFORM_VITA
constexpr size_t kSeCacheMaxTotalBytes     =   2 * kMiB;
constexpr size_t kSeCacheMaxEntries        =  32;
constexpr size_t kStoppedAudioMaxBytes     =   0;        // Free stopped large BGMs immediately on Vita
constexpr size_t kAudioStreamBufBytes      =  32 * kKiB; // Per-stream stdio read buffer (~2s of 128 kbps OGG)
constexpr size_t kAudioStreamRingFrames    =  32768;     // Power-of-2 stereo PCM ring (~128 KB = ~743 ms at 44.1 kHz)
constexpr size_t kAudioStreamStackBytes    = 256 * kKiB; // Dedicated streamer thread stack
constexpr int    kAudioBufferSamples       = 2048;       // ~46.4 ms (multiple of 64 for sceAudioOutOpenPort)
#else
constexpr size_t kSeCacheMaxTotalBytes     =   4 * kMiB;
constexpr size_t kSeCacheMaxEntries        =  48;
constexpr size_t kStoppedAudioMaxBytes     =   8 * kMiB;
constexpr size_t kAudioStreamBufBytes      =  64 * kKiB;
constexpr size_t kAudioStreamRingFrames    =  32768;     // Power-of-2 stereo PCM ring (~128 KB = ~743 ms at 44.1 kHz)
constexpr size_t kAudioStreamStackBytes    = 256 * kKiB;
constexpr int    kAudioBufferSamples       = 1024;
#endif

// --- Decoded-PCM SE Cache (src/native/audio/audio.cpp) ---
constexpr size_t kSePcmMaxSrcBytes         =  96 * kKiB; // Only consider SEs this small for PCM caching
constexpr size_t kSePcmMaxEntryBytes       = 512 * kKiB; // Discard the decode if PCM exceeds this (~3 s stereo)
#ifdef PLATFORM_VITA
constexpr size_t kSePcmCacheMaxBytes       =   3 * kMiB; // ~15 footstep variants is well under 1 MB
constexpr size_t kSePcmCacheMaxEntries     =  48;
#else
constexpr size_t kSePcmCacheMaxBytes       =  12 * kMiB;
constexpr size_t kSePcmCacheMaxEntries     = 128;
#endif

// --- JS Scene Teardown & ImageCache Thresholds (exposed via __native.memoryConfig -> src/shim/mv/memory.js) ---
constexpr double kGcJsHeapLimitMB          =  36.0; // Trigger GC on scene change above this live JS heap
constexpr double kGcCanvasMapLimitMB       =  20.0; // Trigger GC on Map -> Map above this mutable canvas MB
constexpr double kGcCanvasUiLimitMB        =  18.0; // Trigger GC on UI transitions above this mutable canvas MB
constexpr int    kImageCacheKeepOthers     =  16;   // Non-tileset entries kept by _trimImageCacheLRU()
constexpr int    kImageCacheKeepTilesets   =   8;   // Recent tilesets pinned across room transitions
constexpr double kImageCacheLimitPix       = 6000000.0; // ImageCache.limit (6 MPix)

} // namespace mv_config
