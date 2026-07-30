// Heap allocator, A0(33h), A0(34h), A0(37h), A0(38h), A0(39h).
//
// Implements docs/spec/06-heap-and-random.md.

#include <psx/heap.hpp>

#include <psx/mem.hpp>
#include <psx/rom_section.hpp>

// SYS-11a: this whole file is ROM-resident, helpers included.
PSX_ROM_UNIT

namespace {

// The reference keeps these at fixed RAM addresses (0xA0009000 and 0xA000B060); the
// addresses are not part of the interface, only the block format is, so ordinary
// statics do. That is also what lets tests/ build this file natively.
struct HeapState {
  uint8_t* base;         // arena base; advanced past the sentinel at first malloc
  uint8_t* end;          // one past the usable region
  int32_t size;          // as passed to InitHeap, unrounded
  bool ready;            // false until the first malloc lays down the sentinel
  uint32_t* rover;       // header malloc resumes its search from
  uint32_t* roverStart;  // where a search began, for the single wrap-around
};

HeapState g_heap{};

uint32_t headerAt(const uint32_t* h) { return *h; }

uint32_t blockSize(uint32_t header) { return header & psx::kHeapSizeMask; }

bool isAvailable(uint32_t header) {
  return (header & psx::kHeapAvailable) != 0;
}

uint32_t* nextHeader(uint32_t* h) {
  auto* bytes = reinterpret_cast<uint8_t*>(h);
  return reinterpret_cast<uint32_t*>(bytes + blockSize(*h) + 4);
}

void* payloadOf(uint32_t* h) { return reinterpret_cast<uint8_t*>(h) + 4; }

uint32_t* headerOf(void* p) {
  return reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(p) - 4);
}

int32_t roundUp4(int32_t n) {
  return static_cast<int32_t>((static_cast<uint32_t>(n) + 3u) & ~3u);
}

// Absorb every available block directly after `h` into it. Each merge reclaims the
// neighbour's header word as well as its payload -- omitting that would leak four
// bytes per merge and eventually desynchronise the chain.
void coalesceForward(uint32_t* h) {
  for (;;) {
    uint32_t* next = nextHeader(h);
    const uint32_t next_header = headerAt(next);
    if (next_header == psx::kHeapSentinel || !isAvailable(next_header)) {
      return;
    }
    *h = (*h + blockSize(next_header) + 4) | psx::kHeapAvailable;
  }
}

// Split `h` so that it holds exactly `want` bytes, leaving the remainder as an
// available block. Only called when there is room for a remainder header.
void split(uint32_t* h, int32_t want) {
  const uint32_t header = headerAt(h);
  const uint32_t remainder = blockSize(header) - static_cast<uint32_t>(want) - 4;
  auto* rem_header =
      reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(h) + want + 4);
  *rem_header = remainder | psx::kHeapAvailable;
  *h = static_cast<uint32_t>(want);
}

bool prepare() {
  if (g_heap.ready) {
    return true;
  }
  if (g_heap.base == nullptr || g_heap.base >= g_heap.end) {
    return false;
  }
  // The arena starts as one sentinel; the first block is carved out of the tail
  // below. Advancing base past the sentinel matches the reference.
  auto* sentinel = reinterpret_cast<uint32_t*>(g_heap.base);
  *sentinel = psx::kHeapSentinel;
  g_heap.rover = sentinel;
  g_heap.roverStart = sentinel;
  g_heap.base += 4;
  g_heap.ready = true;
  return true;
}

// Turn the untouched tail of the arena into one available block, so the ordinary
// search can satisfy the request from it.
//
// This stands in for the reference's helper at 0xBFC01B80, whose return convention
// is inconsistent between its call sites and unresolved. It can only affect which
// block a request comes from, which is not observable -- see HEAP-6.
bool carveTail(int32_t want) {
  uint32_t* h = g_heap.roverStart;
  // Walk to the sentinel, which is always the last header.
  while (headerAt(h) != psx::kHeapSentinel) {
    h = nextHeader(h);
  }

  auto* sentinel_bytes = reinterpret_cast<uint8_t*>(h);
  // Space left after this header, minus the new sentinel that has to follow.
  const auto available =
      static_cast<int64_t>(g_heap.end - sentinel_bytes) - 4 - 4;
  if (available < want) {
    return false;
  }

  *h = static_cast<uint32_t>(want) | psx::kHeapAvailable;
  *nextHeader(h) = psx::kHeapSentinel;
  return true;
}

}  // namespace

extern "C" {

void psxInitHeap(void* base, int32_t size) {
  g_heap.base = static_cast<uint8_t*>(base);
  g_heap.size = size;
  // Rounded down for the usable extent, matching the reference, which stores the
  // unrounded size but derives the end from the rounded one.
  g_heap.end = g_heap.base + (static_cast<uint32_t>(size) & ~3u);
  g_heap.ready = false;
  g_heap.rover = nullptr;
  g_heap.roverStart = nullptr;
  if (g_heap.base != nullptr) {
    *reinterpret_cast<uint32_t*>(g_heap.base) = 0;
  }
}

void* psxMalloc(int32_t size) {
  if (!prepare()) {
    return nullptr;
  }
  const int32_t want = roundUp4(size);

  // Two passes: the reference wraps to where the search began exactly once before
  // giving up, so a request can still be satisfied by a block behind the rover.
  for (int pass = 0; pass < 2; ++pass) {
    uint32_t* h = g_heap.rover != nullptr ? g_heap.rover : g_heap.roverStart;
    for (;;) {
      const uint32_t header = headerAt(h);

      if (header == psx::kHeapSentinel) {
        break;
      }
      if (!isAvailable(header)) {
        h = nextHeader(h);
        continue;
      }

      coalesceForward(h);
      const uint32_t size_now = blockSize(headerAt(h));

      if (size_now == static_cast<uint32_t>(want)) {
        *h = size_now;  // clears the availability bit
        g_heap.rover = h;
        return payloadOf(h);
      }
      // Needs room for the payload plus the remainder's header.
      if (size_now > static_cast<uint32_t>(want) + 4) {
        split(h, want);
        g_heap.rover = h;
        return payloadOf(h);
      }
      h = nextHeader(h);
    }

    // Reached the sentinel. Try to carve a fresh block out of the tail, then let the
    // second pass find it.
    if (carveTail(want)) {
      g_heap.rover = g_heap.roverStart;
      continue;
    }
    g_heap.rover = g_heap.roverStart;
  }
  return nullptr;
}

void psxFree(void* p) {
  // Deliberately unguarded: the reference is five instructions with no null check,
  // and code relying on free(nullptr) being safe would behave differently here than
  // on the console. Merging is malloc's job.
  *headerOf(p) |= psx::kHeapAvailable;
}

void* psxCalloc(int32_t n, int32_t size) {
  // HEAP-7: the product is allowed to wrap, matching the reference. Clamping would
  // make calloc fail where the console succeeded.
  const auto total = static_cast<int32_t>(static_cast<uint32_t>(n) *
                                          static_cast<uint32_t>(size));
  void* p = psxMalloc(total);
  if (p == nullptr) {
    return nullptr;
  }
  psxBzero(p, total);
  return p;
}

void* psxRealloc(void* p, int32_t size) {
  if (p == nullptr) {
    return psxMalloc(size);
  }
  if (size == 0) {
    // The reference returns an uninitialised stack slot here. HEAP-0: undefined
    // behaviour, so not reproduced.
    psxFree(p);
    return nullptr;
  }

  uint32_t* h = headerOf(p);
  const uint32_t old_size = blockSize(headerAt(h));
  const auto want = static_cast<uint32_t>(roundUp4(size));

  if (old_size >= want) {
    return p;
  }

  // Try to grow in place by absorbing what follows. The block is in use, so mark it
  // available for the walk and put it back afterwards.
  *h |= psx::kHeapAvailable;
  coalesceForward(h);
  const uint32_t grown = blockSize(headerAt(h));
  if (grown >= want) {
    if (grown > want + 4) {
      split(h, static_cast<int32_t>(want));
    } else {
      *h = grown;
    }
    return payloadOf(h);
  }
  *h = grown;  // back in use, now larger than it was

  void* q = psxMalloc(size);
  if (q == nullptr) {
    return nullptr;
  }
  // min(old, new): the reference copies the new size and reads past the old block
  // when growing. HEAP-0, undefined behaviour, so not reproduced.
  const uint32_t copy = grown < want ? grown : want;
  psxMemcpy(q, p, static_cast<int32_t>(copy));
  psxFree(p);
  return q;
}

}  // extern "C"
