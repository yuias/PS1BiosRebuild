// Numeric conversion, A0(0Ch)-A0(12h).
//
// Implements docs/spec/05-numeric-conversion.md, CVT-5 through CVT-9.

#include <psx/convert.hpp>

#include <psx/ctype.hpp>
#include <psx/rom_section.hpp>

namespace {

// Shared scanner for strtol, strtoul and atoi.
//
// `allow_sign` and `allow_octal_o` are the two axes the three callers differ on --
// strtoul has no sign step, and atoi has the sign step but not the 'o' octal form.
// Keeping them one function means the base and prefix rules cannot drift apart, and
// those are the parts most likely to be got wrong.
struct ScanResult {
  uint32_t magnitude;
  int32_t sign;
  const char* end;
};

ScanResult scan(const char* s, int32_t base, bool allow_sign,
                bool allow_octal_o) {
  const char* p = s;
  int32_t sign = 1;

  while ((psx::ctypeFlags(static_cast<unsigned char>(*p)) & psx::kCtypeSpace) !=
         0) {
    ++p;
  }

  if (allow_sign) {
    // Each '-' toggles the sign. The reference achieves this by putting the negate
    // in the loop's delay slot, so it runs once per iteration; "--5" is +5.
    while (*p == '-') {
      ++p;
      sign = -sign;
    }
  }

  // Out of range collapses to 10. Note base 0 lands here too -- it is not treated
  // as "auto-detect".
  if (base < 2 || base > 36) {
    base = 10;
  }

  // A prefix overrides whatever the caller asked for.
  if (*p == '0') {
    ++p;
    if (*p == 'b' || *p == 'B') {
      ++p;
      base = 2;
    } else if (*p == 'x' || *p == 'X') {
      ++p;
      base = 16;
    }
    // Otherwise the '0' stays consumed and the base is unchanged: a bare leading
    // zero does not select octal.
  } else if (allow_octal_o && (*p == 'o' || *p == 'O')) {
    ++p;
    base = 8;
  }

  uint32_t acc = 0;
  const auto ubase = static_cast<uint32_t>(base);
  for (;;) {
    const auto digit = static_cast<uint32_t>(psxTodigit(*p));
    // Unsigned comparison against the base is what makes todigit's 9999999
    // sentinel terminate the scan.
    if (digit >= ubase) {
      break;
    }
    acc = acc * ubase + digit;  // wraps; no overflow detection in the reference
    ++p;
  }

  return {acc, sign, p};
}

}  // namespace

extern "C" {

PSX_ROM_TEXT int32_t psxAbs(int32_t n) {
  if (n < 0) {
    // Unsigned negate: INT32_MIN comes back as itself rather than trapping.
    return static_cast<int32_t>(0u - static_cast<uint32_t>(n));
  }
  return n;
}

PSX_ROM_TEXT int32_t psxLabs(int32_t n) { return psxAbs(n); }

PSX_ROM_TEXT int32_t psxStrtol(const char* s, char** endptr, int32_t base) {
  if (s == nullptr) {
    // endptr is deliberately not written on this path.
    return 0;
  }
  const ScanResult r = scan(s, base, /*allow_sign=*/true, /*allow_octal_o=*/true);
  *endptr = const_cast<char*>(r.end);
  return static_cast<int32_t>(r.magnitude * static_cast<uint32_t>(r.sign));
}

PSX_ROM_TEXT uint32_t psxStrtoul(const char* s, char** endptr, int32_t base) {
  if (s == nullptr) {
    return 0;
  }
  const ScanResult r =
      scan(s, base, /*allow_sign=*/false, /*allow_octal_o=*/true);
  *endptr = const_cast<char*>(r.end);
  return r.magnitude;
}

PSX_ROM_TEXT int32_t psxAtoi(const char* s) {
  if (s == nullptr) {
    return 0;
  }
  // allow_octal_o = false: this is the one thing that stops atoi being a wrapper
  // over strtol. "O777" is 0 here and 511 there.
  const ScanResult r =
      scan(s, 10, /*allow_sign=*/true, /*allow_octal_o=*/false);
  return static_cast<int32_t>(r.magnitude * static_cast<uint32_t>(r.sign));
}

PSX_ROM_TEXT int32_t psxAtol(const char* s) { return psxAtoi(s); }

PSX_ROM_TEXT char* psxAtob(const char* s, int32_t* out) {
  // Initialised because strtol leaves endptr alone when s is null. The reference
  // passes an uninitialised stack slot here and so returns garbage in that case;
  // returning null instead is deterministic and nothing can be relying on the
  // garbage.
  char* end = nullptr;
  const int32_t value = psxStrtol(s, &end, 10);
  *out = value;
  return end;
}

}  // extern "C"
