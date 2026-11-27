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
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <vector>

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "llvh/Support/MathExtras.h"

namespace hermes {
namespace oscompat {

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
  void *p = memalign(alignment, sz);
  if (!p) {
    return std::error_code(ENOMEM, std::generic_category());
  }
  memset(p, 0, sz);
  return p;
}

void vm_free(void *p, size_t /* sz */) {
  free(p);
}

void vm_free_aligned(void *p, size_t /* sz */) {
  free(p);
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
