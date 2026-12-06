#pragma once

#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>

namespace pixel_pool {

using OomReclaimFn = void(*)();

void init();
void shutdown();
void set_oom_reclaim_cb(OomReclaimFn cb);

void* alloc_bytes(size_t n);
void free_bytes(void* ptr) noexcept;

size_t used_bytes();
size_t capacity_bytes();

// Which end of the pool a buffer comes from. Thread-local (loader threads decode while the
// main thread draws), so use AllocKindScope: an early return must not leave a kind latched.
enum class Kind : unsigned char { Draw = 0, FileImage = 1 };
void set_alloc_kind(Kind k);
Kind alloc_kind();

struct AllocKindScope {
	Kind prev;
	explicit AllocKindScope(Kind k) : prev(alloc_kind()) { set_alloc_kind(k); }
	~AllocKindScope() { set_alloc_kind(prev); }
	AllocKindScope(const AllocKindScope&) = delete;
	AllocKindScope& operator=(const AllocKindScope&) = delete;
};

// Lifetimes are counted in frames; set once per frame from the main loop, so tagging an
// allocation costs an atomic read rather than a clock read.
void set_tick(unsigned frame);

// Diagnostics for the MemProf line. `spill_*` is what the pool refused and newlib had to
// take, which is how arena growth gets attributed to pixel buffers or ruled out.
struct Stats {
	size_t capacity;        // pool memblock size, 0 if the memblock could not be reserved
	size_t used;            // allocated pool bytes, including per-block header/alignment
	size_t free_blocks;     // free-list length: a proxy for pool fragmentation
	size_t largest_free;    // biggest single free block, i.e. the largest servable request
	size_t free_lo;         // free bytes below / above the pool midpoint. With the split on
	size_t free_hi;         // these should polarize: draw targets low, file images high
	size_t heap_live;       // bytes this allocator currently holds in the newlib heap
	size_t heap_peak;       // high-water of heap_live
	unsigned long long spill_bytes;   // cumulative bytes the pool refused
	unsigned spill_count;             // allocations the pool refused (>= kPoolMinAlloc)
	unsigned small_count;             // allocations below the pool's minimum block size
	size_t largest_spill;
	unsigned fail_count;              // allocations that returned nullptr
};
Stats stats();

// Pool + newlib dump, then one MemHist line per Kind. `reason` labels the line.
void log_memory_state(const char* reason, size_t wanted_bytes);

template <typename T>
struct PixelAllocator {
	using value_type = T;

	PixelAllocator() noexcept = default;
	template <typename U>
	PixelAllocator(const PixelAllocator<U>&) noexcept {}

	T* allocate(size_t n) {
		if (n == 0) return nullptr;
		if (n > static_cast<size_t>(-1) / sizeof(T)) throw std::bad_alloc();
		void* p = alloc_bytes(n * sizeof(T));
		if (!p) throw std::bad_alloc();
		return static_cast<T*>(p);
	}

	void deallocate(T* p, size_t) noexcept {
		free_bytes(p);
	}

	template <typename U>
	bool operator==(const PixelAllocator<U>&) const noexcept { return true; }
	template <typename U>
	bool operator!=(const PixelAllocator<U>&) const noexcept { return false; }
};

using PixelBuffer = std::vector<uint8_t, PixelAllocator<uint8_t>>;

} // namespace pixel_pool
