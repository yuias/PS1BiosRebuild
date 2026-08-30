// String functions, A0(15h) through A0(24h).
//
// Implements docs/spec/04-string-functions.md.
//
// No hardware access (STR-10), so tests/ builds this natively.

#include <psx/string.hpp>

#include <psx/rom_section.hpp>

// SYS-11a: this whole file is ROM-resident, helpers included.
PSX_ROM_UNIT

namespace {

// Explicitly signed: plain `char` signedness is implementation-defined, and the
// comparison result has to be signed-char based on both the target and the host
// that runs the tests (STR-3).
using Char = signed char;

const Char* asChars(const char* p) { return reinterpret_cast<const Char*>(p); }

// True if c occurs in the NUL-terminated set. An empty set matches nothing.
bool inSet(Char c, const Char* set) {
  for (const Char* p = set; *p != 0; ++p) {
    if (*p == c) {
      return true;
    }
  }
  return false;
}

// STR-9a: the reference's other membership test, and it is inverted. It walks the set
// and keeps going only while the character matches, so it answers true when the character
// equals *every* member -- for a set of one that reads as "is this the delimiter", and for
// a set of two distinct characters it can never be true. An empty set matches vacuously,
// which is also what the reference does with it. Do not "fix" this; STR-9a is why.
bool equalsEvery(Char c, const Char* set) {
  for (const Char* p = set; *p != 0; ++p) {
    if (*p != c) {
      return false;
    }
  }
  return true;
}

// STR-9b: the buffer and the saved position, in this order and adjacent, so an input of
// kStrtokBufferBytes characters or more destroys the saved position first -- which is what
// the reference's layout does. A struct rather than two objects, because the adjacency is
// the requirement and a linker is free to reorder two globals.
constexpr int32_t kStrtokBufferBytes = 256;

struct StrtokState {
  char buffer[kStrtokBufferBytes];
  char* saved;
};

StrtokState g_strtok;

// Shared by strspn and strcspn, which differ only in the sense of the test.
int32_t countRun(const char* s, const char* set, bool want_in_set) {
  const Char* p = asChars(s);
  const Char* q = asChars(set);
  int32_t count = 0;
  while (p[count] != 0 && inSet(p[count], q) == want_in_set) {
    ++count;
  }
  return count;
}

}  // namespace

extern "C" {

char* psxStrcat(char* dst, const char* src) {
  if (dst == nullptr || src == nullptr) {
    return nullptr;
  }
  char* out = dst;
  while (*out != 0) {
    ++out;
  }
  while ((*out++ = *src++) != 0) {
  }
  return dst;
}

char* psxStrncat(char* dst, const char* src, int32_t n) {
  if (dst == nullptr || src == nullptr) {
    return nullptr;
  }
  char* out = dst;
  while (*out != 0) {
    ++out;
  }
  int32_t copied = 0;
  while (copied < n && *src != 0) {
    *out++ = *src++;
    ++copied;
  }
  // Unlike strncpy, strncat always terminates (STR-6).
  *out = 0;
  return dst;
}

int32_t psxStrcmp(const char* a, const char* b) {
  // Three-way null result, ±1 rather than a character difference (STR-4).
  if (a == nullptr || b == nullptr) {
    if (a == b) {
      return 0;
    }
    return a != nullptr ? 1 : -1;
  }
  const Char* p = asChars(a);
  const Char* q = asChars(b);
  while (*p != 0 && *p == *q) {
    ++p;
    ++q;
  }
  return static_cast<int32_t>(*p) - static_cast<int32_t>(*q);
}

int32_t psxStrncmp(const char* a, const char* b, int32_t n) {
  if (a == nullptr || b == nullptr) {
    if (a == b) {
      return 0;
    }
    return a != nullptr ? 1 : -1;
  }
  const Char* p = asChars(a);
  const Char* q = asChars(b);
  for (int32_t i = 0; i < n; ++i) {
    if (p[i] != q[i]) {
      return static_cast<int32_t>(p[i]) - static_cast<int32_t>(q[i]);
    }
    if (p[i] == 0) {
      return 0;
    }
  }
  return 0;
}

char* psxStrcpy(char* dst, const char* src) {
  if (dst == nullptr || src == nullptr) {
    return nullptr;
  }
  char* out = dst;
  while ((*out++ = *src++) != 0) {
  }
  return dst;
}

char* psxStrncpy(char* dst, const char* src, int32_t n) {
  if (dst == nullptr || src == nullptr) {
    return nullptr;
  }
  int32_t i = 0;
  while (i < n && src[i] != 0) {
    dst[i] = src[i];
    ++i;
  }
  // Pad, and deliberately do not terminate when src filled all n (STR-6).
  while (i < n) {
    dst[i] = 0;
    ++i;
  }
  return dst;
}

int32_t psxStrlen(const char* s) {
  if (s == nullptr) {
    return 0;
  }
  int32_t n = 0;
  while (s[n] != 0) {
    ++n;
  }
  return n;
}

char* psxStrchr(const char* s, int32_t c) {
  if (s == nullptr) {
    return nullptr;
  }
  const Char want = static_cast<Char>(c & 0xFF);
  for (const Char* p = asChars(s);; ++p) {
    if (*p == want) {
      return const_cast<char*>(reinterpret_cast<const char*>(p));
    }
    if (*p == 0) {
      return nullptr;
    }
  }
}

// STR-2: index is strchr under its BSD name. The reference has two identical
// bodies; one implementation keeps them from drifting.
char* psxIndex(const char* s, int32_t c) { return psxStrchr(s, c); }

char* psxStrrchr(const char* s, int32_t c) {
  if (s == nullptr) {
    return nullptr;
  }
  const Char want = static_cast<Char>(c & 0xFF);
  const Char* start = asChars(s);
  const Char* p = start;
  while (*p != 0) {
    ++p;
  }
  // Starts at the terminator, so strrchr(s, 0) finds it.
  for (;; --p) {
    if (*p == want) {
      return const_cast<char*>(reinterpret_cast<const char*>(p));
    }
    if (p == start) {
      return nullptr;
    }
  }
}

char* psxRindex(const char* s, int32_t c) {
  return psxStrrchr(s, c);
}

char* psxStrpbrk(const char* s, const char* accept) {
  // No null check: the reference has none, and adding one would let a caller
  // passing nullptr observe a result the console never produced (STR-4).
  const Char* p = asChars(s);
  const Char* set = asChars(accept);

  if (*p == 0) {
    return nullptr;
  }
  for (; *p != 0; ++p) {
    if (inSet(*p, set)) {
      return const_cast<char*>(reinterpret_cast<const char*>(p));
    }
  }
  // STR-8a: the reference returns the original s here, not nullptr. Reproduced
  // deliberately -- do not "fix" this; tests assert it.
  return const_cast<char*>(s);
}

int32_t psxStrspn(const char* s, const char* accept) {
  return countRun(s, accept, true);
}

int32_t psxStrcspn(const char* s, const char* reject) {
  return countRun(s, reject, false);
}

char* psxStrstr(const char* haystack, const char* needle) {
  // STR-8b: transcribes the reference's matcher, defects included. Two of them:
  //
  //   * On a mismatch the haystack cursor advances from where the mismatch
  //     happened rather than from one past the failed candidate's start, so a
  //     match beginning inside a failed candidate is missed.
  //   * match_start is only assigned on the "needle has more characters" path, so
  //     a single-character needle never updates it and the function reports the
  //     start of the haystack instead of where the character was found.
  //
  // Reproduced deliberately; the tests assert both. Do not "fix" this.
  const Char* const h_begin = asChars(haystack);
  const Char* h = h_begin;
  const Char* const n = asChars(needle);

  const Char* cursor = n;
  const Char* match_start = h_begin;
  bool have_start = false;

  if (*h == 0) {
    return nullptr;
  }

  while (*h != 0) {
    if (*cursor != *h) {
      // A reset clears the flag but leaves match_start alone, matching the
      // reference -- which is how a stale value survives to be returned.
      cursor = n;
      have_start = false;
    } else {
      ++cursor;
      if (*cursor == 0) {
        return const_cast<char*>(reinterpret_cast<const char*>(match_start));
      }
      if (!have_start) {
        match_start = h;
        have_start = true;
      }
    }
    ++h;
  }
  return nullptr;
}

char* psxStrtok(const char* s, const char* delim) {
  // STR-9: this is the reference's strtok, which is a broken one. Read
  // docs/spec/04-string-functions.md STR-9a before changing a line of it -- every
  // difference from C's strtok below is deliberate and is asserted by tests/.
  char* cur;
  if (s != nullptr) {
    // STR-9b: no bound, as the reference has none. An over-long input runs off the end
    // of the buffer and through `saved`, which is why they are adjacent.
    psxStrcpy(g_strtok.buffer, s);
    cur = g_strtok.buffer;
  } else if (g_strtok.saved != nullptr) {
    cur = g_strtok.saved;
  } else {
    // STR-9c: ours, not the reference's. Nothing has tokenised yet, so there is nothing
    // to continue; the buffer is empty and the walk below answers null.
    cur = g_strtok.buffer;
  }
  char* const start = cur;
  const Char* const set = asChars(delim);

  // Find the end of the token. There is no skip-leading-delimiters step, which is why a
  // string starting with a delimiter yields an empty first token.
  while (*cur != 0 && !inSet(static_cast<Char>(*cur), set)) {
    ++cur;
  }
  if (*cur == 0 && cur == start) {
    g_strtok.saved = cur;
    return nullptr;
  }

  // Skip the run of delimiters -- or rather, fail to, for any set of more than one
  // distinct character (STR-9a).
  while (*cur != 0 && equalsEvery(static_cast<Char>(*cur), set)) {
    *cur = 0;
    ++cur;
  }
  if (*cur == 0 && cur == start) {
    g_strtok.saved = cur;
    return nullptr;
  }

  // STR-9a: unconditional. When the loop above consumed the delimiter, this lands on the
  // first character of the next token and destroys it. It also advances past a terminator
  // it has just rewritten, so after the last token `saved` points outside the copy.
  *cur = 0;
  ++cur;
  g_strtok.saved = cur;
  return start;
}

}  // extern "C"
