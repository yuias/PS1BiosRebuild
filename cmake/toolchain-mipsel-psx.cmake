# CMake toolchain file for the PlayStation (PSX) R3000A target.
#
# The BIOS is a freestanding image: no host libc, no startup files, no dynamic
# loader. CMAKE_SYSTEM_NAME=Generic tells CMake to skip all host-platform
# assumptions.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR mipsel)

# Debian and Ubuntu ship versioned binaries (clang-22, ld.lld-22); the official
# Windows and macOS installers do not. Probe rather than assume, so the same
# toolchain file works on all of them. Override -DPSX_LLVM_SUFFIX=... to pin a
# particular version when several are installed.
if(NOT DEFINED PSX_LLVM_SUFFIX)
  find_program(PSX_PROBE_VERSIONED_CLANG clang-22)
  if(PSX_PROBE_VERSIONED_CLANG)
    set(PSX_LLVM_SUFFIX "-22")
  else()
    set(PSX_LLVM_SUFFIX "")
  endif()
endif()
set(PSX_LLVM_SUFFIX "${PSX_LLVM_SUFFIX}"
    CACHE STRING "Version suffix of the LLVM tool binaries")

# Resolve to absolute paths. On Windows the build tool does not necessarily
# inherit the PATH that configured the project.
function(psxFindTool out_var name)
  find_program(${out_var} NAMES "${name}${PSX_LLVM_SUFFIX}" "${name}" REQUIRED)
endfunction()

psxFindTool(PSX_CC clang)
psxFindTool(PSX_CXX clang++)
psxFindTool(PSX_AR llvm-ar)
psxFindTool(PSX_RANLIB llvm-ranlib)
psxFindTool(PSX_LD ld.lld)
psxFindTool(PSX_OBJCOPY llvm-objcopy)
psxFindTool(PSX_OBJDUMP llvm-objdump)

set(CMAKE_C_COMPILER "${PSX_CC}")
set(CMAKE_CXX_COMPILER "${PSX_CXX}")
set(CMAKE_ASM_COMPILER "${PSX_CC}")
set(CMAKE_AR "${PSX_AR}")
set(CMAKE_RANLIB "${PSX_RANLIB}")

set(CMAKE_C_COMPILER_TARGET mipsel-none-elf)
set(CMAKE_CXX_COMPILER_TARGET mipsel-none-elf)
set(CMAKE_ASM_COMPILER_TARGET mipsel-none-elf)

# CMake's default compiler check links an executable, which needs a linker
# script we only supply for real targets. A static library is enough to prove
# the compiler works.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# R3000A code generation.
#
# -march=mips1              R3000A implements MIPS-I only.
# -mno-check-zero-division  LLVM otherwise emits `teq`, a MIPS-II instruction
#                           the R3000A decodes as a reserved instruction.
# -mno-abicalls / -fno-pic  No GOT, no $gp-relative call sequences.
# -G0                       Disable the small-data section; $gp is not set up
#                           by a BIOS-hosted environment.
# -msoft-float              No FPU. COP2 (GTE) is driven explicitly instead.
set(PSX_ARCH_FLAGS
    -march=mips1
    -mno-check-zero-division
    -mno-abicalls
    -fno-pic
    -G0
    -msoft-float
    -fomit-frame-pointer)

# LLVM prints "MIPS-I support is experimental" on every invocation. It is
# expected and would otherwise drown out real diagnostics.
list(APPEND PSX_ARCH_FLAGS -Wno-unused-command-line-argument)

set(PSX_FREESTANDING_FLAGS
    -ffreestanding
    -fno-builtin
    -fno-stack-protector
    -fno-unwind-tables
    -fno-asynchronous-unwind-tables)

string(JOIN " " PSX_COMMON_FLAGS ${PSX_ARCH_FLAGS} ${PSX_FREESTANDING_FLAGS})

set(CMAKE_C_FLAGS_INIT "${PSX_COMMON_FLAGS}")
set(CMAKE_ASM_FLAGS_INIT "${PSX_COMMON_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT
    "${PSX_COMMON_FLAGS} -fno-exceptions -fno-rtti -fno-threadsafe-statics")

# Link with ld.lld directly rather than through the clang driver. For
# mipsel-none-elf the driver delegates to the host gcc, which then reaches for
# the host GNU ld and fails on MIPS objects; -fuse-ld=lld does not help because
# the delegation happens first. Invoking the linker ourselves also means link
# flags are plain ld flags with no -Wl, wrapping.
set(CMAKE_LINKER "${PSX_LD}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "--build-id=none")

set(PSX_LINK_RULE
    "<CMAKE_LINKER> <LINK_FLAGS> <OBJECTS> -o <TARGET> <LINK_LIBRARIES>")
set(CMAKE_CXX_LINK_EXECUTABLE "${PSX_LINK_RULE}")
set(CMAKE_ASM_LINK_EXECUTABLE "${PSX_LINK_RULE}")

# Only look inside the project for headers and libraries; the host sysroot is
# irrelevant for a bare-metal MIPS image.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
