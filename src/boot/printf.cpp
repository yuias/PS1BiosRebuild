// printf: A0(3Fh).
//
// Implements docs/spec/25-printf.md.
//
// SYS-11a: ROM-resident. psxPutchar is a B-function in the relocated kernel, so this
// cannot call it by name -- psxRomPutchar in src/boot/tty_rom_shim.cpp goes through the
// B0 vector, exactly as the reference's thunk at 0xBFC0D880 does (PRN-11, CON-3).

#include <psx/printf.hpp>

#include <psx/rom_section.hpp>

PSX_ROM_UNIT

extern "C" void psxRomPutchar(int32_t c);

namespace {

// PRN-2, PRN-4. Bit values match the reference's so a reader comparing the two does not
// have to translate.
enum Flag : uint32_t {
  kLong = 0x01,
  kLongDouble = 0x02,  // PRN-2b: parsed, never read
  kShort = 0x04,
  kAlternate = 0x08,
  kLeftAlign = 0x10,
  kZeroPad = 0x20,
  kHexPrefix = 0x40,  // internal
};

constexpr const char* kLowerDigits = "0123456789abcdef";
constexpr const char* kUpperDigits = "0123456789ABCDEF";

// 32 bits of octal is 11 digits, plus one for '#'s leading zero. One spare so the
// prepend cannot run off the front even if the widest case is reached.
constexpr int32_t kConversionBytes = 13;

// PRN-4b: classified and bounded, on CHR-3c's reasoning -- one comparison rather than a
// call to another ROM function.
bool isDigit(int32_t c) { return c >= '0' && c <= '9'; }

void emit(char c) { psxRomPutchar(static_cast<unsigned char>(c)); }

void pad(char c, int32_t from, int32_t to) {
  for (int32_t i = from; i < to; ++i) {
    emit(c);
  }
}

// PRN-5a: `h` sign-extends BEFORE the conversion treats the value as unsigned, which is
// why %hx of (short)-1 is ffffffff. The argument occupies a full word either way.
//
// Takes the fetched word rather than the va_list: a va_list is an array type on some
// hosts, so it cannot be passed by reference and stay portable.
int32_t narrow(uint32_t flags, int32_t raw) {
  return (flags & kShort) != 0 ? static_cast<int16_t>(raw) : raw;
}

}  // namespace

extern "C" {

int32_t psxVprintf(int32_t, const char* fmt, va_list args) {
  int32_t count = 0;
  if (fmt == nullptr) {
    return 0;
  }

  while (*fmt != '\0') {
    if (*fmt != '%') {
      emit(*fmt++);
      ++count;
      continue;
    }
    ++fmt;

    uint32_t flags = 0;
    int32_t width = 0;
    int32_t precision = -1;  // PRN-4: -1 means none
    char sign = 0;

    // PRN-4: one loop over flags, width, precision and length, as the reference has it --
    // so a flag appearing after a width is accepted there and here alike.
    char spec = 0;
    for (bool parsing = true; parsing;) {
      const char c = *fmt++;
      switch (c) {
        case ' ':
          // PRN-4a: only when nothing has claimed the sign yet.
          if (sign == 0) {
            sign = ' ';
          }
          continue;
        case '+':
          sign = '+';  // unconditional, so '+' wins whichever came first
          continue;
        case '-':
          flags |= kLeftAlign;
          continue;
        case '#':
          flags |= kAlternate;
          continue;
        case '0':
          flags |= kZeroPad;  // PRN-4: does not begin the width
          continue;
        case '*':
          width = va_arg(args, int32_t);
          if (width < 0) {
            // The reference negates and falls into the '-' handler.
            width = -width;
            flags |= kLeftAlign;
          }
          continue;
        case '.': {
          int32_t value = 0;
          if (*fmt == '*') {
            ++fmt;
            value = va_arg(args, int32_t);
          } else {
            while (isDigit(*fmt)) {
              value = value * 10 + (*fmt++ - '0');
            }
          }
          precision = value < 0 ? -1 : value;  // PRN-4: negative means none
          continue;
        }
        case 'l':
          flags |= kLong;
          continue;
        case 'h':
          flags |= kShort;
          continue;
        case 'L':
          flags |= kLongDouble;  // PRN-2b
          continue;
        default:
          break;
      }
      if (isDigit(c)) {
        width = c - '0';
        while (isDigit(*fmt)) {
          width = width * 10 + (*fmt++ - '0');
        }
        continue;
      }
      spec = c;
      parsing = false;
    }

    // PRN-2: a NUL inside a spec ends the format.
    if (spec == '\0') {
      return count;
    }

    char buffer[kConversionBytes];
    const char* text = nullptr;
    int32_t length = 0;
    uint32_t radix = 0;
    uint32_t value = 0;
    // PRN-6: the reference keeps the precision in a slot the spec cleared to 0 and only
    // the NUMBER path writes. So a precision affects a string's length (PRN-7) and
    // nothing else -- not its zero padding and not its field width.
    int32_t precision_pad = 0;
    const char* digits = kLowerDigits;

    switch (spec) {
      case 'c':
        buffer[0] = static_cast<char>(va_arg(args, int32_t));
        text = buffer;
        length = 1;
        sign = 0;
        break;

      case 's': {
        const char* s = va_arg(args, const char*);
        // PRN-7: not a fault. Note puts spells its fallback differently (CHR-7).
        text = s != nullptr ? s : "(null)";
        while (text[length] != '\0' && (precision < 0 || length < precision)) {
          ++length;
        }
        sign = 0;
        break;
      }

      case 'n': {
        // PRN-8: emits nothing and skips the field path entirely.
        void* p = va_arg(args, void*);
        if ((flags & kShort) != 0) {
          *static_cast<int16_t*>(p) = static_cast<int16_t>(count);
        } else {
          *static_cast<int32_t*>(p) = count;
        }
        continue;
      }

      case 'D':
        flags |= kLong;
        [[fallthrough]];
      case 'd':
      case 'i': {
        int32_t signed_value = narrow(flags, va_arg(args, int32_t));
        if (signed_value < 0) {
          sign = '-';
          signed_value = -signed_value;
        }
        value = static_cast<uint32_t>(signed_value);
        radix = 10;
        break;
      }

      case 'O':
        flags |= kLong;
        [[fallthrough]];
      case 'o':
        value = static_cast<uint32_t>(narrow(flags, va_arg(args, int32_t)));
        radix = 8;
        sign = 0;
        break;

      case 'U':
        flags |= kLong;
        [[fallthrough]];
      case 'u':
        value = static_cast<uint32_t>(narrow(flags, va_arg(args, int32_t)));
        radix = 10;
        sign = 0;
        break;

      case 'X':
        digits = kUpperDigits;
        [[fallthrough]];
      case 'x':
        value = static_cast<uint32_t>(narrow(flags, va_arg(args, int32_t)));
        radix = 16;
        sign = 0;
        break;

      case 'p':
        value = va_arg(args, uint32_t);
        radix = 16;
        sign = 0;
        break;

      default:
        // PRN-2a: everything else prints itself. This is how %% works, and why there is
        // no floating point -- %f emits an 'f'.
        emit(spec);
        ++count;
        continue;
    }

    if (radix != 0) {
      precision_pad = precision;
      // PRN-5: '#' with a non-zero hex value asks for the prefix.
      if ((flags & kAlternate) != 0 && radix == 16 && value != 0) {
        flags |= kHexPrefix;
      }
      if (value == 0 && precision == 0) {
        // PRN-5: nothing at all, not even a '0'.
        text = buffer;
        length = 0;
      } else {
        char* p = buffer + kConversionBytes;
        do {
          *--p = digits[value % radix];
          value /= radix;
        } while (value != 0);
        // PRN-5: '#' on octal prepends a '0' unless there already is one.
        if ((flags & kAlternate) != 0 && radix == 8 && *p != '0') {
          *--p = '0';
        }
        text = p;
        length = static_cast<int32_t>(buffer + kConversionBytes - p);
      }
    }

    // PRN-5: a precision cancels zero-padding.
    if (precision >= 0) {
      flags &= ~static_cast<uint32_t>(kZeroPad);
    }

    // -- PRN-6: the field, in seven steps ---------------------------------------------
    int32_t total = length + (sign != 0 ? 1 : 0) + ((flags & kHexPrefix) != 0 ? 2 : 0);
    // PRN-6b: the precision is measured against the total, sign and prefix included --
    // which is why %.5d of -42 is "-0042" and not C's "-00042".
    const int32_t content = total > precision_pad ? total : precision_pad;

    if ((flags & (kLeftAlign | kZeroPad)) == 0) {
      pad(' ', content, width);
    }
    if (sign != 0) {
      emit(sign);
    }
    if ((flags & kHexPrefix) != 0) {
      emit('0');
      // PRN-6a: the conversion character, not a literal 'x'. This is what makes %#X give
      // 0X and %#x give 0x from one path.
      emit(spec);
    }
    if ((flags & (kLeftAlign | kZeroPad)) == kZeroPad) {
      pad('0', content, width);
    }
    pad('0', total, precision_pad);
    for (int32_t i = 0; i < length; ++i) {
      emit(text[i]);
    }
    if ((flags & kLeftAlign) != 0) {
      pad(' ', content, width);
    }

    // PRN-6c: the field's width, not the characters emitted.
    count += content > width ? content : width;
  }
  return count;
}

int32_t psxPrintf(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  // PRN-3: the 1 is what the reference passes and what the engine ignores.
  const int32_t n = psxVprintf(1, fmt, args);
  va_end(args);
  return n;
}

}  // extern "C"
