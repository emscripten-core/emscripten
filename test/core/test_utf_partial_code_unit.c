// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <emscripten.h>

EM_JS_DEPS(deps, "$UTF16ToString,$stringToUTF16,$UTF32ToString");

// Pointers are passed as BigInt under wasm64, so convert them with Number().

EM_JS(int, utf16_to_string_length, (const uint16_t* ptr, int maxBytesToRead, bool ignoreNul), {
  return UTF16ToString(Number(ptr), maxBytesToRead, ignoreNul).length;
});

EM_JS(int, utf32_to_string_length, (const uint32_t* ptr, int maxBytesToRead, bool ignoreNul), {
  return UTF32ToString(Number(ptr), maxBytesToRead, ignoreNul).length;
});

EM_JS(int, string_to_utf16, (uint16_t* ptr, int maxBytesToWrite), {
  return stringToUTF16('hello', Number(ptr), maxBytesToWrite);
});

#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))

// The UTF-16 and UTF-32 functions take their limits in bytes.  A limit that is
// not a multiple of the code unit size leaves room for only part of the last
// code unit, so that code unit must be neither read nor written.
int main() {
  uint16_t utf16[41];
  for (int i = 0; i < 40; ++i) utf16[i] = 'a' + i % 26;
  utf16[40] = 0;
  static const int utf16_limits[] = {0, 1, 2, 3, 4, 5, 32, 33, 34, 35};
  for (int ignoreNul = 0; ignoreNul <= 1; ++ignoreNul) {
    printf("UTF16ToString%s\n", ignoreNul ? ", ignoreNul" : "");
    for (int i = 0; i < ARRAY_SIZE(utf16_limits); ++i) {
      int n = utf16_limits[i];
      printf("  maxBytesToRead=%d: %d code units\n", n, utf16_to_string_length(utf16, n, ignoreNul));
    }
  }

  uint32_t utf32[41];
  for (int i = 0; i < 40; ++i) utf32[i] = 'a' + i % 26;
  utf32[40] = 0;
  static const int utf32_limits[] = {0, 1, 3, 4, 5, 7, 8, 9};
  for (int ignoreNul = 0; ignoreNul <= 1; ++ignoreNul) {
    printf("UTF32ToString%s\n", ignoreNul ? ", ignoreNul" : "");
    for (int i = 0; i < ARRAY_SIZE(utf32_limits); ++i) {
      int n = utf32_limits[i];
      printf("  maxBytesToRead=%d: %d code units\n", n, utf32_to_string_length(utf32, n, ignoreNul));
    }
  }

  printf("stringToUTF16\n");
  for (int n = 0; n <= 13; ++n) {
    uint16_t buffer[16];
    memset(buffer, 0xAA, sizeof(buffer));
    int ret = string_to_utf16(buffer, n);
    int written = sizeof(buffer);
    while (written > 0 && ((uint8_t*)buffer)[written - 1] == 0xAA) --written;
    printf("  maxBytesToWrite=%d: returned %d, wrote %d bytes\n", n, ret, written);
  }
  return 0;
}
