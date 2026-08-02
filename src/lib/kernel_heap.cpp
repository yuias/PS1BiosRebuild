// The kernel's own allocator.
//
// Implements docs/spec/44-kernel-allocator.md.
//
// B- and C-functions, so kernel-resident -- no PSX_ROM_UNIT. Fully portable: there is no
// hardware here and nothing for a shim to hold, which makes this the first group since
// the file control block table with no target-only part at all.
//
// KMEM-7: this is not src/lib/heap.cpp. The two are independent heaps that share only the
// word "malloc", and neither is built on the other.

#include <psx/kernel_heap.hpp>

namespace {

// KMEM-1, KMEM-3. The reference keeps these as six kernel words; ours are six variables,
// because none of them is at an ABI-fixed address.
//
// Addresses are uintptr_t rather than uint32_t: on the target the two are the same width
// and none of these words is at an ABI-fixed address, so nothing about the reproduction
// depends on truncating them. Tags never hold an address (KMEM-2 -- they hold sizes and
// the sentinel), so the arithmetic below stays exactly 32-bit where it matters.
uintptr_t g_cursor;
uintptr_t g_limit;
uint32_t g_heapSize;
uintptr_t g_rover;
uintptr_t g_roverStart;
int32_t g_carved;

uint32_t roundUp4(uint32_t n) { return (n + 3) & ~3u; }

uint32_t* tagAt(uintptr_t address) { return reinterpret_cast<uint32_t*>(address); }

// KMEM-2: the size a tag carries, with the free bit masked off. The reference masks with
// ~3 rather than ~1 when it steps over a block, which is the same thing for the sizes it
// can produce -- they are always multiples of four.
uint32_t tagSize(uint32_t tag) { return tag & ~3u; }

// KMEM-6: take space out of the region nothing has carved yet, as a FREE block, and let
// the caller re-scan.
int32_t carve(uint32_t req) {
  uint32_t size;
  if (req == 0) {
    if (g_cursor >= g_limit) {
      return -1;
    }
    size = 0;
  } else {
    const uint32_t big = g_heapSize > req ? g_heapSize : req;
    const uint32_t small = g_heapSize < req ? g_heapSize : req;
    const uint32_t span = static_cast<uint32_t>(g_limit - g_cursor);
    const uint32_t avail = ((span / 4) * 4) - 4;
    if (avail >= big) {
      // KMEM-6: unreachable for any heap psxSysInitMemory built, because avail is at most
      // heapSize - 4 and big is at least heapSize. Written anyway: unlike KMEM-3a's and
      // KMEM-4b's dead code this one is dead only because of an inequality between two
      // values a caller supplies.
      size = big;
    } else if (avail >= small) {
      size = small;
    } else {
      return -1;
    }
  }

  *tagAt(g_cursor + roundUp4(size)) = kPsxKernelHeapSentinel;
  // KMEM-6: marked free, so the scan finds it on the way round rather than being handed
  // it directly.
  *tagAt(g_cursor - 4) = size | kPsxKernelHeapFreeBit;
  g_cursor += roundUp4(size + 4);
  return 0;
}

}  // namespace

extern "C" {

uintptr_t psxKernelHeapCursor() { return g_cursor; }
uintptr_t psxKernelHeapLimit() { return g_limit; }
uintptr_t psxKernelHeapRover() { return g_rover; }
int32_t psxKernelHeapCarved() { return g_carved; }

// -- KMEM-3: the region -----------------------------------------------------------------

void psxSysInitMemory(void* base, int32_t size) {
  const uintptr_t address = reinterpret_cast<uintptr_t>(base);
  const uint32_t bytes = static_cast<uint32_t>(size);
  g_cursor = address;
  // KMEM-3a: the reference also stores a zero at `base` here. The first allocation
  // overwrites the same word with the sentinel and nothing reads it in between, so it is
  // dead and is not written.
  g_limit = address + (bytes / 4) * 4 + 4;
  g_heapSize = bytes;
  g_carved = 0;
}

// -- KMEM-4: allocate ---------------------------------------------------------------------

void* psxKernelMalloc(int32_t n) {
  // KMEM-5.
  const uint32_t req = roundUp4(static_cast<uint32_t>(n));

  if (g_carved == 0) {
    // KMEM-7a: on an uninitialised heap both of these are zero, so this is where a
    // machine that never called psxSysInitMemory stops -- forever, and quietly.
    if (g_cursor >= g_limit) {
      return nullptr;
    }
    *tagAt(g_cursor) = kPsxKernelHeapSentinel;
    g_rover = g_cursor;
    g_roverStart = g_cursor;
    g_cursor += 4;
    if (carve(req) != 0) {
      return nullptr;
    }
    g_carved = 1;
  }

  int32_t retries = kPsxKernelHeapRetries;
  for (;;) {
    const uint32_t tag = *tagAt(g_rover);

    if ((tag & kPsxKernelHeapFreeBit) != 0) {
      if (tag == (req | kPsxKernelHeapFreeBit)) {
        // Exact fit. KMEM-4: the rover is left here, so the next search starts past it.
        *tagAt(g_rover) = tag & ~kPsxKernelHeapFreeBit;
        return reinterpret_cast<void*>(g_rover + 4);
      }
      if ((req | kPsxKernelHeapFreeBit) < tag) {
        // Split. The remainder keeps the free bit because `tag` carried it: the
        // subtraction takes the bit along.
        *tagAt(g_rover + roundUp4(req) + 4) = tag - req - 4;
        *tagAt(g_rover) = req;
        return reinterpret_cast<void*>(g_rover + 4);
      }
      // KMEM-4b: the reference tests `tag < req` again here. It is always true, so the
      // arm behind it is unreachable and is not written.
      const uintptr_t next = g_rover + tagSize(tag) + 4;
      const uint32_t nextTag = *tagAt(next);
      if (nextTag == kPsxKernelHeapSentinel) {
        retries -= 1;
        if (retries > 0) {
          g_rover = g_roverStart;
          continue;
        }
        if (carve(req) == 0) {
          continue;
        }
        // KMEM-4c: this path answers 0 and the one below answers -1.
        return nullptr;
      }
      if ((nextTag & kPsxKernelHeapFreeBit) != 0) {
        // KMEM-4: forward only, one neighbour at a time, and only while a request is
        // being served -- psxKernelFree does none of this.
        *tagAt(g_rover) = tag + (nextTag & ~kPsxKernelHeapFreeBit) + 4;
      } else {
        g_rover = next;
      }
      continue;
    }

    if (tag == kPsxKernelHeapSentinel) {
      retries -= 1;
      if (retries > 0) {
        g_rover = g_roverStart;
        continue;
      }
      if (carve(req) == 0) {
        continue;
      }
      // KMEM-4c: and this one answers -1, for the same condition.
      return reinterpret_cast<void*>(~static_cast<uintptr_t>(0));
    }

    g_rover = g_rover + tagSize(tag) + 4;
  }
}

// -- KMEM-4a: free ---------------------------------------------------------------------

void psxKernelFree(void* p) {
  *tagAt(reinterpret_cast<uintptr_t>(p) - 4) |= kPsxKernelHeapFreeBit;
}

}  // extern "C"
