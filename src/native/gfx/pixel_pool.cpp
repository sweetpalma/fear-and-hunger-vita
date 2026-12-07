#include "gfx/pixel_pool.h"
#include "platform/platform.h"
#include "vita_config.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <mutex>

#ifdef PLATFORM_VITA
#include <malloc.h>
#include <psp2/kernel/sysmem.h>
#endif

namespace pixel_pool {

namespace {

std::atomic<OomReclaimFn> g_oom_cb{nullptr};

// Diagnostics only; relaxed throughout. Allocation happens on the ImageLoader workers as
// well as the main thread, so these have to be atomic even though nothing reads them hot.
std::atomic<size_t> g_heap_live{0};
std::atomic<size_t> g_heap_peak{0};
std::atomic<unsigned long long> g_spill_bytes{0};
std::atomic<unsigned> g_spill_count{0};
std::atomic<unsigned> g_small_count{0};
std::atomic<size_t> g_largest_spill{0};
std::atomic<unsigned> g_fail_count{0};
std::atomic<unsigned> g_tick{0};

thread_local Kind t_kind = Kind::Draw;

template <typename T>
void raise_max(std::atomic<T>& slot, T value) {
	T cur = slot.load(std::memory_order_relaxed);
	while (value > cur && !slot.compare_exchange_weak(cur, value, std::memory_order_relaxed)) {
	}
}

// Payload-size buckets for the MemHist line.
constexpr int kBuckets = 5;
const char* const kBucketNames[kBuckets] = {"<64K", "<256K", "<1M", "<4M", "4M+"};

int bucket_of(size_t payload) {
	if (payload < 64 * 1024) return 0;
	if (payload < 256 * 1024) return 1;
	if (payload < 1024 * 1024) return 2;
	if (payload < 4 * 1024 * 1024) return 3;
	return 4;
}

struct BucketStats {
	std::atomic<unsigned> live{0};
	std::atomic<unsigned> total{0};
	std::atomic<unsigned> spills{0};
	std::atomic<unsigned> freed{0};
	std::atomic<unsigned long long> life_frames{0};
};
BucketStats g_hist[2][kBuckets];

#ifdef PLATFORM_VITA

constexpr size_t kBlockAlign   = 64;
constexpr size_t kHdrBytes     = 16;
constexpr size_t kFtrBytes     = 4;
constexpr size_t kPoolMinAlloc = 4096;
constexpr size_t kMinSplit     = 4096;

// `link` (free) and `meta` (allocated) share 8 bytes; only free blocks are on the free list,
// so the two never overlap. Offsets, not pointers, to hold the header at 16 bytes anywhere.
constexpr uint32_t kNoBlock = 0xFFFFFFFFu;

struct BlockHdr {
	uint32_t size;       // Total block size (header + payload + footer), multiple of 64
	uint32_t is_free;    // 1 = free, 0 = allocated
	union {
		struct {
			uint32_t prev;   // byte offset from g_base, or kNoBlock
			uint32_t next;
		} link;
		struct {
			uint32_t tick;   // frame the block was handed out on
			uint8_t kind;
			uint8_t bucket;
			uint16_t pad;
		} meta;
	};
};
static_assert(sizeof(BlockHdr) == kHdrBytes, "BlockHdr must stay 16 bytes");

std::mutex g_mu;
SceUID g_memblock_uid = -1;
uint8_t* g_base = nullptr;
uint8_t* g_end = nullptr;
uint32_t g_free_head = kNoBlock;
size_t g_used_bytes = 0;

inline size_t align_up(size_t n, size_t a) {
	return (n + a - 1) & ~(a - 1);
}

inline BlockHdr* blk_at(uint32_t off) {
	return off == kNoBlock ? nullptr : reinterpret_cast<BlockHdr*>(g_base + off);
}

inline uint32_t off_of(const BlockHdr* blk) {
	return static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(blk) - g_base);
}

inline void write_footer(BlockHdr* blk) {
	uint32_t tag = blk->size | (blk->is_free ? 1u : 0u);
	std::memcpy(reinterpret_cast<uint8_t*>(blk) + blk->size - kFtrBytes, &tag, kFtrBytes);
}

inline void unlink_free(BlockHdr* blk) {
	if (BlockHdr* prev = blk_at(blk->link.prev)) {
		prev->link.next = blk->link.next;
	} else {
		g_free_head = blk->link.next;
	}
	if (BlockHdr* next = blk_at(blk->link.next)) {
		next->link.prev = blk->link.prev;
	}
	blk->link.prev = kNoBlock;
	blk->link.next = kNoBlock;
}

inline void link_free(BlockHdr* blk) {
	blk->link.prev = kNoBlock;
	blk->link.next = g_free_head;
	if (BlockHdr* head = blk_at(g_free_head)) {
		head->link.prev = off_of(blk);
	}
	g_free_head = off_of(blk);
}

inline void make_free(BlockHdr* blk, size_t size) {
	blk->size = static_cast<uint32_t>(size);
	blk->is_free = 1;
	blk->link.prev = kNoBlock;
	blk->link.next = kNoBlock;
	write_footer(blk);
}

void note_pool_alloc(BlockHdr* blk, size_t payload, Kind kind) {
	int b = bucket_of(payload);
	blk->meta.tick = g_tick.load(std::memory_order_relaxed);
	blk->meta.kind = static_cast<uint8_t>(kind);
	blk->meta.bucket = static_cast<uint8_t>(b);
	blk->meta.pad = 0;
	BucketStats& s = g_hist[static_cast<int>(kind)][b];
	s.live.fetch_add(1, std::memory_order_relaxed);
	s.total.fetch_add(1, std::memory_order_relaxed);
}

// Must run before the block rejoins the free list, which overwrites `meta`.
void note_pool_free(BlockHdr* blk) {
	int k = blk->meta.kind < 2 ? blk->meta.kind : 0;
	int b = blk->meta.bucket < kBuckets ? blk->meta.bucket : 0;
	BucketStats& s = g_hist[k][b];
	unsigned now = g_tick.load(std::memory_order_relaxed);
	unsigned age = now >= blk->meta.tick ? now - blk->meta.tick : 0;
	s.life_frames.fetch_add(age, std::memory_order_relaxed);
	s.freed.fetch_add(1, std::memory_order_relaxed);
	if (s.live.load(std::memory_order_relaxed) > 0) {
		s.live.fetch_sub(1, std::memory_order_relaxed);
	}
}

// Carves `need` out of `blk` at the end `from_top` selects. Choosing a high block is not
// enough on its own -- its low end would still be stranded below the allocation.
void* carve_locked(BlockHdr* blk, size_t need, bool from_top) {
	unlink_free(blk);
	size_t total = blk->size;
	size_t slack = total - need;
	BlockHdr* out = blk;
	if (slack >= kMinSplit) {
		if (from_top) {
			out = reinterpret_cast<BlockHdr*>(reinterpret_cast<uint8_t*>(blk) + slack);
			make_free(blk, slack);
			link_free(blk);
		} else {
			auto* rem = reinterpret_cast<BlockHdr*>(reinterpret_cast<uint8_t*>(blk) + need);
			make_free(rem, slack);
			link_free(rem);
		}
		out->size = static_cast<uint32_t>(need);
	}
	out->is_free = 0;
	write_footer(out);
	g_used_bytes += out->size;
	return reinterpret_cast<uint8_t*>(out) + kHdrBytes;
}

void* try_alloc_pool_locked(size_t n, Kind kind) {
	if (!g_base || n < kPoolMinAlloc) return nullptr;
	size_t need = align_up(kHdrBytes + n + kFtrBytes, kBlockAlign);

	const bool split = mv_config::kPoolSplitBytes > 0;
	const bool from_top = split && kind == Kind::FileImage && n >= mv_config::kPoolSplitBytes;

	BlockHdr* best = nullptr;
	for (BlockHdr* cur = blk_at(g_free_head); cur != nullptr; cur = blk_at(cur->link.next)) {
		if (cur->size < need) continue;
		if (!best) {
			best = cur;
			continue;
		}
		if (!split) {
			// Pre-split behaviour: best fit, so large holes stay intact.
			if (cur->size < best->size) best = cur;
			if (best->size == need) break;
		} else if (from_top ? (cur > best) : (cur < best)) {
			// Address-extremity fit: each class packs toward its own end of the pool, so
			// one class's survivors cannot strand the other's free space.
			best = cur;
		}
	}
	if (!best) return nullptr;
	void* p = carve_locked(best, need, from_top);
	note_pool_alloc(reinterpret_cast<BlockHdr*>(static_cast<uint8_t*>(p) - kHdrBytes), n, kind);
	return p;
}

void free_info_locked(size_t& blocks, size_t& largest, size_t& free_lo, size_t& free_hi) {
	blocks = 0;
	largest = 0;
	free_lo = 0;
	free_hi = 0;
	// Free bytes each side of the midpoint, clamping straddling blocks: shows whether the
	// split has polarized the pool.
	const size_t cap = static_cast<size_t>(g_end - g_base);
	const size_t mid = cap / 2;
	for (BlockHdr* cur = blk_at(g_free_head); cur != nullptr; cur = blk_at(cur->link.next)) {
		++blocks;
		if (cur->size > largest) largest = cur->size;
		size_t start = off_of(cur);
		size_t end = start + cur->size;
		free_lo += (start < mid) ? (std::min(end, mid) - start) : 0;
		free_hi += (end > mid) ? (end - std::max(start, mid)) : 0;
	}
}

// malloc_usable_size, so the add and its matching subtract always agree.
void note_heap_alloc(void* p, size_t wanted, bool spilled) {
	size_t sz = malloc_usable_size(p);
	raise_max(g_heap_peak, g_heap_live.fetch_add(sz, std::memory_order_relaxed) + sz);
	if (spilled) {
		g_spill_count.fetch_add(1, std::memory_order_relaxed);
		g_spill_bytes.fetch_add(wanted, std::memory_order_relaxed);
		raise_max(g_largest_spill, wanted);
	} else {
		g_small_count.fetch_add(1, std::memory_order_relaxed);
	}
}

void note_heap_free(void* p) {
	size_t sz = malloc_usable_size(p);
	size_t cur = g_heap_live.load(std::memory_order_relaxed);
	while (true) {
		size_t next = (cur > sz) ? cur - sz : 0;
		if (g_heap_live.compare_exchange_weak(cur, next, std::memory_order_relaxed)) break;
	}
}

// Spills are what grow the newlib arena, so each sizeable one is logged. Rate-limited: they
// came in bursts per map load before the split.
constexpr size_t kSpillLogMinBytes = 64 * 1024;

void log_spill(size_t n, Kind kind) {
	int b = bucket_of(n);
	g_hist[static_cast<int>(kind)][b].spills.fetch_add(1, std::memory_order_relaxed);
	if (n < kSpillLogMinBytes) return;
	unsigned seen = g_spill_count.load(std::memory_order_relaxed);
	if (seen > 64 && (seen % 32) != 0) return;

	size_t used = 0, cap = 0, blocks = 0, largest = 0, lo = 0, hi = 0;
	{
		std::lock_guard<std::mutex> lock(g_mu);
		used = g_used_bytes;
		cap = (g_base && g_end > g_base) ? static_cast<size_t>(g_end - g_base) : 0;
		free_info_locked(blocks, largest, lo, hi);
	}
	const double kMb = 1024.0 * 1024.0;
	platform::log_info("CanvasPool spill #%u: %uKB kind=%s | pool %.1f/%.0fMB free=%u blk big=%.2fMB lo=%.1f hi=%.1f -> newlib",
					   seen, static_cast<unsigned>(n / 1024),
					   kind == Kind::FileImage ? "img" : "draw",
					   static_cast<double>(used) / kMb, static_cast<double>(cap) / kMb,
					   static_cast<unsigned>(blocks),
					   static_cast<double>(largest) / kMb,
					   static_cast<double>(lo) / kMb, static_cast<double>(hi) / kMb);
}

#endif // PLATFORM_VITA

} // namespace

void init() {
#ifdef PLATFORM_VITA
	std::lock_guard<std::mutex> lock(g_mu);
	if (g_base) return;
	const size_t try_sizes[] = {
		mv_config::kVitaCanvasPoolBytes,
		48 * mv_config::kMiB,
		36 * mv_config::kMiB,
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
		make_free(root, sz);
		g_free_head = 0;
		platform::log_info("CanvasPool: %u MB isolated memblock at %p (split at %u KB)",
						   static_cast<unsigned>(sz / mv_config::kMiB), raw,
						   static_cast<unsigned>(mv_config::kPoolSplitBytes / mv_config::kKiB));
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
	g_free_head = kNoBlock;
	g_used_bytes = 0;
#endif
}

void set_oom_reclaim_cb(OomReclaimFn cb) {
	g_oom_cb.store(cb, std::memory_order_release);
}

void* alloc_bytes(size_t n) {
	if (n == 0) return nullptr;
#ifdef PLATFORM_VITA
	const bool poolable = (n >= kPoolMinAlloc);
	const Kind kind = t_kind;
	for (int attempt = 0; attempt < 2; ++attempt) {
		if (poolable) {
			std::lock_guard<std::mutex> lock(g_mu);
			if (void* p = try_alloc_pool_locked(n, kind)) {
				return p;
			}
		}
		if (void* p = std::malloc(n)) {
			note_heap_alloc(p, n, poolable);
			if (poolable) log_spill(n, kind);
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
	// Next stop is std::bad_alloc, which MV turns into a black screen via
	// Graphics.printError, so dump which allocator ran out while we still can.
	g_fail_count.fetch_add(1, std::memory_order_relaxed);
	log_memory_state("ALLOC FAILED", n);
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
		note_pool_free(blk);   // reads meta, which the free-list links below overwrite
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
	note_heap_free(ptr);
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

void set_alloc_kind(Kind k) {
	t_kind = k;
}

Kind alloc_kind() {
	return t_kind;
}

void set_tick(unsigned frame) {
	g_tick.store(frame, std::memory_order_relaxed);
}

Stats stats() {
	Stats s{};
#ifdef PLATFORM_VITA
	{
		std::lock_guard<std::mutex> lock(g_mu);
		s.capacity = (g_base && g_end > g_base) ? static_cast<size_t>(g_end - g_base) : 0;
		s.used = g_used_bytes;
		free_info_locked(s.free_blocks, s.largest_free, s.free_lo, s.free_hi);
	}
	s.heap_live = g_heap_live.load(std::memory_order_relaxed);
	s.heap_peak = g_heap_peak.load(std::memory_order_relaxed);
	s.spill_bytes = g_spill_bytes.load(std::memory_order_relaxed);
	s.spill_count = g_spill_count.load(std::memory_order_relaxed);
	s.small_count = g_small_count.load(std::memory_order_relaxed);
	s.largest_spill = g_largest_spill.load(std::memory_order_relaxed);
	s.fail_count = g_fail_count.load(std::memory_order_relaxed);
#endif
	return s;
}

void log_memory_state(const char* reason, size_t wanted_bytes) {
#ifdef PLATFORM_VITA
	Stats s = stats();
	struct mallinfo mi = mallinfo();
	const double kMb = 1024.0 * 1024.0;
	char want[32] = {0};
	if (wanted_bytes > 0) {
		// %u, not %zu: Vita newlib's printf has no 'z' modifier and printed it literally,
		// shifting every later argument.
		std::snprintf(want, sizeof(want), " want=%uKB", static_cast<unsigned>(wanted_bytes / 1024));
	}
	platform::log_info(
		"MemProf [%s]%s | pool %.1f/%.0fMB free=%u blk big=%.2fMB lo=%.1f hi=%.1f"
		" | spill %u/%.0fMB max=%.2fMB small=%u fail=%u"
		" | nlpx %.1f/%.1fMB | newlib live=%.1f arena=%.1f free=%.1fMB chunks=%d top=%.2fMB"
		" | reads %.0fMB max=%.2fMB",
		reason, want,
		static_cast<double>(s.used) / kMb, static_cast<double>(s.capacity) / kMb,
		static_cast<unsigned>(s.free_blocks), static_cast<double>(s.largest_free) / kMb,
		static_cast<double>(s.free_lo) / kMb, static_cast<double>(s.free_hi) / kMb,
		s.spill_count, static_cast<double>(s.spill_bytes) / kMb,
		static_cast<double>(s.largest_spill) / kMb, s.small_count, s.fail_count,
		static_cast<double>(s.heap_live) / kMb, static_cast<double>(s.heap_peak) / kMb,
		static_cast<double>(static_cast<unsigned>(mi.uordblks)) / kMb,
		static_cast<double>(static_cast<unsigned>(mi.arena)) / kMb,
		static_cast<double>(static_cast<unsigned>(mi.fordblks)) / kMb,
		mi.ordblks,
		static_cast<double>(static_cast<unsigned>(mi.keepcost)) / kMb,
		static_cast<double>(platform::file_read_bytes_total()) / kMb,
		static_cast<double>(platform::file_read_bytes_largest()) / kMb);

	// Per class: live/total and mean lifetime per size bucket, i.e. whether splitting by
	// class is the right key.
	for (int k = 0; k < 2; ++k) {
		char line[320];
		int at = std::snprintf(line, sizeof(line), "MemHist %s |", k ? "img " : "draw");
		for (int b = 0; b < kBuckets && at > 0 && at < static_cast<int>(sizeof(line)); ++b) {
			BucketStats& h = g_hist[k][b];
			unsigned freed = h.freed.load(std::memory_order_relaxed);
			unsigned long long life = h.life_frames.load(std::memory_order_relaxed);
			at += std::snprintf(line + at, sizeof(line) - at, " %s:%u/%u sp=%u life=%uf |",
								kBucketNames[b],
								h.live.load(std::memory_order_relaxed),
								h.total.load(std::memory_order_relaxed),
								h.spills.load(std::memory_order_relaxed),
								freed ? static_cast<unsigned>(life / freed) : 0u);
		}
		platform::log_info("%s", line);
	}
#else
	(void)reason;
	(void)wanted_bytes;
#endif
}

} // namespace pixel_pool
