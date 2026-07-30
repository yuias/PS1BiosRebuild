// Memory primitives, A0(27h) through A0(2Eh).
//
// Implements docs/spec/03-memory-primitives.md.
//
// No hardware access anywhere in this file (MEM-8), so tests/ compiles it with
// the host toolchain and exercises it directly.

#include <psx/mem.hpp>

#include <psx/rom_section.hpp>

namespace {

using Byte = unsigned char;

// Copies forward. Callers have already rejected null and non-positive n.
void copyForward(Byte* dst, const Byte* src, int32_t n) {
  for (int32_t i = 0; i < n; ++i) {
    dst[i] = src[i];
  }
}

}  // namespace

extern "C" {

PSX_ROM_TEXT void* psxBcopy(const void* src, void* dst, int32_t n) {
  // src, not dst, is the checked pointer here -- see MEM-3. The asymmetry is
  // inherited from the reference and is observable.
  if (src == nullptr) {
    return nullptr;
  }
  if (n > 0) {
    copyForward(static_cast<Byte*>(dst), static_cast<const Byte*>(src), n);
  }
  // Returns the source, which is what the reference does; BSD bcopy returns void.
  return const_cast<void*>(src);
}

PSX_ROM_TEXT void* psxBzero(void* dst, int32_t n) {
  // n <= 0 returns null rather than dst (MEM-4). Deliberate: the reference lets
  // the degenerate-length case fall into the same exit as the null-pointer case.
  if (dst == nullptr || n <= 0) {
    return nullptr;
  }
  Byte* out = static_cast<Byte*>(dst);
  for (int32_t i = 0; i < n; ++i) {
    out[i] = 0;
  }
  return dst;
}

PSX_ROM_TEXT int32_t psxBcmp(const void* a, const void* b, int32_t n) {
  if (a == nullptr || b == nullptr || n <= 0) {
    return 0;
  }
  const Byte* p = static_cast<const Byte*>(a);
  const Byte* q = static_cast<const Byte*>(b);
  for (int32_t i = 0; i < n; ++i) {
    if (p[i] != q[i]) {
      // Unsigned-byte difference, not a normalised sign (MEM-6).
      return static_cast<int32_t>(p[i]) - static_cast<int32_t>(q[i]);
    }
  }
  return 0;
}

PSX_ROM_TEXT void* psxMemcpy(void* dst, const void* src, int32_t n) {
  if (dst == nullptr) {
    return nullptr;
  }
  if (n > 0) {
    copyForward(static_cast<Byte*>(dst), static_cast<const Byte*>(src), n);
  }
  return dst;
}

PSX_ROM_TEXT void* psxMemset(void* dst, int32_t c, int32_t n) {
  if (dst == nullptr || n <= 0) {
    return nullptr;
  }
  Byte* out = static_cast<Byte*>(dst);
  const Byte fill = static_cast<Byte>(c & 0xFF);
  for (int32_t i = 0; i < n; ++i) {
    out[i] = fill;
  }
  return dst;
}

PSX_ROM_TEXT void* psxMemmove(void* dst, const void* src, int32_t n) {
  if (dst == nullptr) {
    return nullptr;
  }
  if (n <= 0) {
    return dst;
  }

  Byte* out = static_cast<Byte*>(dst);
  const Byte* in = static_cast<const Byte*>(src);

  // Backward only for the one arrangement where a forward copy would overwrite
  // source bytes it has not read yet (MEM-5).
  if (in < out && out < in + n) {
    for (int32_t i = n - 1; i >= 0; --i) {
      out[i] = in[i];
    }
  } else {
    copyForward(out, in, n);
  }
  return dst;
}

PSX_ROM_TEXT int32_t psxMemcmp(const void* a, const void* b, int32_t n) {
  // The reference has two separate but identical bodies for bcmp and memcmp.
  // One implementation with a forwarding call is the same observable behaviour.
  return psxBcmp(a, b, n);
}

PSX_ROM_TEXT void* psxMemchr(const void* s, int32_t c, int32_t n) {
  if (s == nullptr || n <= 0) {
    return nullptr;
  }
  const Byte* p = static_cast<const Byte*>(s);
  const Byte want = static_cast<Byte>(c & 0xFF);
  for (int32_t i = 0; i < n; ++i) {
    if (p[i] == want) {
      return const_cast<Byte*>(p + i);
    }
  }
  return nullptr;
}

}  // extern "C"
