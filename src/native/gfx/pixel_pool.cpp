#include "gfx/pixel_pool.h"
#include "platform/platform.h"
#include "vita_config.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#ifdef PLATFORM_VITA
#include <psp2/kernel/sysmem.h>
#endif

namespace pixel_pool {

namespace {

std::atomic<OomReclaimFn> g_oom_cb{nullptr};

#ifdef PLATFORM_VITA

constexpr size_t kBlockAlign   = 64;
constexpr size_t kHdrBytes     = 16;
constexpr size_t kFtrBytes     = 4;
constexpr size_t kPoolMinAlloc = 4096;
constexpr size_t kMinSplit     = 4096;

struct BlockHdr {
	uint32_t size;       // Total block size (header + payload + footer), multiple of 64
	uint32_t is_free;    // 1 = free, 0 = allocated
	BlockHdr* prev_free;
	BlockHdr* next_free;
};
static_assert(sizeof(BlockHdr) == kHdrBytes, "BlockHdr must be 16 bytes on Vita ARMv7");

std::mutex g_mu;
SceUID g_memblock_uid = -1;
uint8_t* g_base = nullptr;
uint8_t* g_end = nullptr;
BlockHdr* g_free_head = nullptr;
size_t g_used_bytes = 0;

inline size_t align_up(size_t n, size_t a) {
	return (n + a - 1) & ~(a - 1);
}

inline void write_footer(BlockHdr* blk) {
	uint32_t tag = blk->size | (blk->is_free ? 1u : 0u);
	std::memcpy(reinterpret_cast<uint8_t*>(blk) + blk->size - kFtrBytes, &tag, kFtrBytes);
}

inline void unlink_free(BlockHdr* blk) {
	if (blk->prev_free) {
		blk->prev_free->next_free = blk->next_free;
	} else {
		g_free_head = blk->next_free;
	}
	if (blk->next_free) {
		blk->next_free->prev_free = blk->prev_free;
	}
	blk->prev_free = nullptr;
	blk->next_free = nullptr;
}

inline void link_free(BlockHdr* blk) {
	blk->prev_free = nullptr;
	blk->next_free = g_free_head;
	if (g_free_head) {
		g_free_head->prev_free = blk;
	}
	g_free_head = blk;
}

void* try_alloc_pool_locked(size_t n) {
	if (!g_base || n < kPoolMinAlloc) return nullptr;
	size_t need = align_up(kHdrBytes + n + kFtrBytes, kBlockAlign);

	// Best-fit scan over free list (typically < 100 blocks, keeps large holes intact)
	BlockHdr* best = nullptr;
	for (BlockHdr* cur = g_free_head; cur != nullptr; cur = cur->next_free) {
		if (cur->size >= need) {
			if (!best || cur->size < best->size) {
				best = cur;
				if (cur->size == need) break;
			}
		}
	}
	if (!best) return nullptr;

	unlink_free(best);
	if (best->size - need >= kMinSplit) {
		auto* rem = reinterpret_cast<BlockHdr*>(reinterpret_cast<uint8_t*>(best) + need);
		rem->size = static_cast<uint32_t>(best->size - need);
		rem->is_free = 1;
		rem->prev_free = nullptr;
		rem->next_free = nullptr;
		write_footer(rem);
		link_free(rem);
		best->size = static_cast<uint32_t>(need);
	}
	best->is_free = 0;
	write_footer(best);
	g_used_bytes += best->size;
	return reinterpret_cast<uint8_t*>(best) + kHdrBytes;
}

#endif // PLATFORM_VITA

} // namespace

void init() {
#ifdef PLATFORM_VITA
	std::lock_guard<std::mutex> lock(g_mu);
	if (g_base) return;
	const size_t try_sizes[] = {
		mv_config::kVitaCanvasPoolBytes,
		32 * mv_config::kMiB,
		24 * mv_config::kMiB,
		16 * mv_config::kMiB
	};
	for (size_t sz : try_sizes) {
		SceUID uid = sceKernelAllocMemBlock("CanvasPool", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, sz, nullptr);
		if (uid < 0) continue;
		void* raw = nullptr;
		if (sceKernelGetMemBlockBase(uid, &raw) < 0 || !raw) {
			sceKernelFreeMemBlock(uid);
			continue;
		}
		g_memblock_uid = uid;
		g_base = static_cast<uint8_t*>(raw);
		g_end = g_base + sz;
		g_used_bytes = 0;

		auto* root = reinterpret_cast<BlockHdr*>(g_base);
		root->size = static_cast<uint32_t>(sz);
		root->is_free = 1;
		root->prev_free = nullptr;
		root->next_free = nullptr;
		write_footer(root);
		g_free_head = root;
		platform::log_info("CanvasPool: %u MB isolated memblock at %p",
						   static_cast<unsigned>(sz / mv_config::kMiB), raw);
		return;
	}
	platform::log_error("CanvasPool: failed to allocate dedicated memblock, using newlib heap");
#endif
}

void shutdown() {
#ifdef PLATFORM_VITA
	std::lock_guard<std::mutex> lock(g_mu);
	if (g_memblock_uid >= 0) {
		sceKernelFreeMemBlock(g_memblock_uid);
		g_memblock_uid = -1;
	}
	g_base = nullptr;
	g_end = nullptr;
	g_free_head = nullptr;
	g_used_bytes = 0;
#endif
}

void set_oom_reclaim_cb(OomReclaimFn cb) {
	g_oom_cb.store(cb, std::memory_order_release);
}

void* alloc_bytes(size_t n) {
	if (n == 0) return nullptr;
#ifdef PLATFORM_VITA
	for (int attempt = 0; attempt < 2; ++attempt) {
		if (n >= kPoolMinAlloc) {
			std::lock_guard<std::mutex> lock(g_mu);
			if (void* p = try_alloc_pool_locked(n)) {
				return p;
			}
		}
		if (void* p = std::malloc(n)) {
			return p;
		}
		if (attempt == 0) {
			OomReclaimFn cb = g_oom_cb.load(std::memory_order_acquire);
			if (cb) {
				cb();
				continue;
			}
		}
		break;
	}
	return nullptr;
#else
	void* p = std::malloc(n);
	if (!p) {
		OomReclaimFn cb = g_oom_cb.load(std::memory_order_acquire);
		if (cb) {
			cb();
			p = std::malloc(n);
		}
	}
	return p;
#endif
}

void free_bytes(void* ptr) noexcept {
	if (!ptr) return;
#ifdef PLATFORM_VITA
	auto* p = static_cast<uint8_t*>(ptr);
	if (g_base && p >= g_base && p < g_end) {
		std::lock_guard<std::mutex> lock(g_mu);
		auto* blk = reinterpret_cast<BlockHdr*>(p - kHdrBytes);
		g_used_bytes = (g_used_bytes >= blk->size) ? (g_used_bytes - blk->size) : 0;
		blk->is_free = 1;

		// Coalesce with next physical block
		uint8_t* next_addr = reinterpret_cast<uint8_t*>(blk) + blk->size;
		if (next_addr < g_end) {
			auto* next = reinterpret_cast<BlockHdr*>(next_addr);
			if (next->is_free) {
				unlink_free(next);
				blk->size += next->size;
			}
		}

		// Coalesce with previous physical block via its 4-byte footer tag
		if (reinterpret_cast<uint8_t*>(blk) > g_base) {
			uint32_t prev_tag = 0;
			std::memcpy(&prev_tag, reinterpret_cast<uint8_t*>(blk) - kFtrBytes, kFtrBytes);
			if ((prev_tag & 1u) != 0) {
				uint32_t prev_sz = prev_tag & ~1u;
				auto* prev = reinterpret_cast<BlockHdr*>(reinterpret_cast<uint8_t*>(blk) - prev_sz);
				unlink_free(prev);
				prev->size += blk->size;
				blk = prev;
			}
		}

		write_footer(blk);
		link_free(blk);
		return;
	}
#endif
	std::free(ptr);
}

size_t used_bytes() {
#ifdef PLATFORM_VITA
	std::lock_guard<std::mutex> lock(g_mu);
	return g_used_bytes;
#else
	return 0;
#endif
}

size_t capacity_bytes() {
#ifdef PLATFORM_VITA
	std::lock_guard<std::mutex> lock(g_mu);
	return (g_base && g_end > g_base) ? static_cast<size_t>(g_end - g_base) : 0;
#else
	return 0;
#endif
}

} // namespace pixel_pool
