# Post-build guard: the ROM image must be exactly the size of the physical part.
#
# Undersized means --pad-to did not apply; oversized means a section escaped its
# MEMORY region. Both produce an image that silently misbehaves in an emulator,
# so fail the build instead.

if(NOT EXISTS "${IMAGE}")
  message(FATAL_ERROR "ROM image was not produced: ${IMAGE}")
endif()

file(SIZE "${IMAGE}" actual_size)

if(NOT actual_size EQUAL EXPECTED_SIZE)
  message(FATAL_ERROR
      "ROM image size mismatch: ${IMAGE} is ${actual_size} bytes, "
      "expected ${EXPECTED_SIZE}")
endif()

message(STATUS "ROM image OK: ${IMAGE} (${actual_size} bytes)")
