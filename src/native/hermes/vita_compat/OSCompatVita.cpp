/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#ifdef __vita__

#include "hermes/Support/ErrorHandling.h"
#include "hermes/Support/OSCompat.h"

#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <mutex>
#include <vector>

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#include "llvh/Support/MathExtras.h"

namespace hermes {
namespace oscompat {

namespace {

// Dedicated 64 MB OS memblock pool for 4 MB-aligned Hermes HadesGC segments.
// Completely isolated from newlib dlmalloc so Canvas2D / ImageLoader allocations
// can NEVER fragment or starve Hermes GC segment allocations!
constexpr size_t kSegSize = 4 * 1024 * 1024;
constexpr size_t kNumSegs = 16; // 64 MB usable
constexpr size_t kPoolAllocBytes = (kNumSegs + 1) * kSegSize; // +4 MB for 4 MB alignment slack

std::mutex g_pool_mu;
SceUID g_pool_uid = -1;
uintptr_t g_pool_base = 0;
bool g_slot_used[kNumSegs] = {};

void ensure_pool_init() {
  if (g_pool_base != 0) return;
  SceUID uid = sceKernelAllocMemBlock("HermesHeap", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, kPoolAllocBytes, nullptr);
  if (uid < 0) return;
  void *raw = nullptr;
  if (sceKernelGetMemBlockBase(uid, &raw) < 0 || !raw) {
    sceKernelFreeMemBlock(uid);
    return;
  }
  g_pool_uid = uid;
  uintptr_t addr = reinterpret_cast<uintptr_t>(raw);
  g_pool_base = (addr + kSegSize - 1) & ~(kSegSize - 1);
}

void *pool_alloc_seg() {
  std::lock_guard<std::mutex> lock(g_pool_mu);
  ensure_pool_init();
  if (!g_pool_base) return nullptr;
  for (size_t i = 0; i < kNumSegs; ++i) {
    if (!g_slot_used[i]) {
      g_slot_used[i] = true;
      return reinterpret_cast<void *>(g_pool_base + i * kSegSize);
    }
  }
  return nullptr;
}

bool pool_free_seg(void *p) {
  std::lock_guard<std::mutex> lock(g_pool_mu);
  if (!g_pool_base) return false;
  uintptr_t addr = reinterpret_cast<uintptr_t>(p);
  if (addr < g_pool_base || addr >= g_pool_base + kNumSegs * kSegSize) return false;
  size_t idx = (addr - g_pool_base) / kSegSize;
  g_slot_used[idx] = false;
  return true;
}

} // namespace

#ifndef NDEBUG
static size_t testPgSz = 0;
void set_test_page_size(size_t pageSz) { testPgSz = pageSz; }
void reset_test_page_size() { testPgSz = 0; }
static constexpr size_t unsetVMAllocLimit = std::numeric_limits<size_t>::max();
static size_t totalVMAllocLimit = unsetVMAllocLimit;
void set_test_vm_allocate_limit(size_t totSz) { totalVMAllocLimit = totSz; }
void unset_test_vm_allocate_limit() { totalVMAllocLimit = unsetVMAllocLimit; }
#endif

static inline size_t page_size_real() {
  return 4096;
}

size_t page_size() {
#ifndef NDEBUG
  if (testPgSz != 0) return testPgSz;
#endif
  return page_size_real();
}

llvh::ErrorOr<void *> vm_allocate(size_t sz, void * /* hint */) {
  return vm_allocate_aligned(sz, page_size(), nullptr);
}

llvh::ErrorOr<void *>
vm_allocate_aligned(size_t sz, size_t alignment, void * /* hint */) {
  if (alignment < page_size()) alignment = page_size();
  if (sz == kSegSize && alignment <= kSegSize) {
    if (void *p = pool_alloc_seg()) {
      memset(p, 0, sz);
      return p;
    }
  }
  void *p = memalign(alignment, sz);
  if (!p) {
    return std::error_code(ENOMEM, std::generic_category());
  }
  memset(p, 0, sz);
  return p;
}

void vm_free(void *p, size_t /* sz */) {
  if (!pool_free_seg(p)) {
    free(p);
  }
}

void vm_free_aligned(void *p, size_t /* sz */) {
  if (!pool_free_seg(p)) {
    free(p);
  }
}

llvh::ErrorOr<void *>
vm_reserve_aligned(size_t sz, size_t alignment, void *hint) {
  return vm_allocate_aligned(sz, alignment, hint);
}

void vm_release_aligned(void *p, size_t sz) {
  vm_free_aligned(p, sz);
}

llvh::ErrorOr<void *> vm_commit(void *p, size_t /* sz */) {
  return p;
}

void vm_uncommit(void * /* p */, size_t /* sz */) {}
void vm_hugepage(void * /* p */, size_t /* sz */) {}
void vm_unused(void * /* p */, size_t /* sz */) {}
void vm_prefetch(void * /* p */, size_t /* sz */) {}
void vm_name(void * /* p */, size_t /* sz */, const char * /* name */) {}

bool vm_protect(void * /* p */, size_t /* sz */, ProtectMode /* mode */) {
  return true;
}

bool vm_madvise(void * /* p */, size_t /* sz */, MAdvice /* advice */) {
  return true;
}

llvh::ErrorOr<size_t> vm_footprint(char * /* start */, char * /* end */) {
  return std::error_code(ENOSYS, std::generic_category());
}

int pages_in_ram(const void * /* p */, size_t /* sz */, llvh::SmallVectorImpl<int> * /* runs */) {
  return -1;
}

uint64_t peak_rss() { return 0; }
uint64_t current_rss() { return 0; }
uint64_t current_private_dirty() { return 0; }

std::vector<std::string> get_vm_protect_modes(const void * /* p */, size_t /* sz */) {
  return std::vector<std::string>{};
}

bool num_context_switches(long &voluntary, long &involuntary) {
  voluntary = involuntary = -1;
  return false;
}

uint64_t global_thread_id() {
  return (uint64_t)sceKernelGetThreadId();
}

namespace detail {

std::pair<const void *, size_t> thread_stack_bounds_impl() {
  SceKernelThreadInfo info;
  memset(&info, 0, sizeof(info));
  info.size = sizeof(info);
  if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) == 0 && info.stack && info.stackSize > 0) {
    const char *high = static_cast<const char *>(info.stack) + info.stackSize;
    return {high, static_cast<size_t>(info.stackSize)};
  }
  /* Fallback: estimate from current stack pointer (2 MB stack) */
  volatile char sp_marker = 0;
  return {const_cast<const char *>(&sp_marker) + 65536, 1024 * 1024};
}

} // namespace detail

void set_thread_name(const char * /* name */) {}

std::chrono::microseconds thread_cpu_time() {
  return std::chrono::microseconds(sceKernelGetProcessTimeWide());
}

bool thread_page_fault_count(int64_t * /* outMinorFaults */, int64_t * /* outMajorFaults */) {
  return false;
}

std::string thread_name() { return "vita_main"; }
std::vector<bool> sched_getaffinity() { return std::vector<bool>(); }
int sched_getcpu() { return 0; }

bool set_env(const char * /* name */, const char * /* value */) { return false; }
bool unset_env(const char * /* name */) { return false; }

void *SigAltStackLeakSuppressor::stackRoot_{nullptr};
SigAltStackLeakSuppressor::~SigAltStackLeakSuppressor() {}

} // namespace oscompat
} // namespace hermes

#endif // __vita__
