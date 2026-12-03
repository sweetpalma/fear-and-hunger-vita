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
