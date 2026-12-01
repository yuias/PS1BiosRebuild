cmake_minimum_required(VERSION 3.28)

project(PS1BiosRebuild
        VERSION 0.1.0
        DESCRIPTION "Clean-room reimplementation of the PlayStation BIOS"
        LANGUAGES CXX ASM)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Generic")
  message(FATAL_ERROR
      "This project only builds for the PSX target. Configure with:\n"
      "  cmake -B build -G Ninja "
      "-DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mipsel-psx.cmake")
endif()

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE MinSizeRel CACHE STRING "" FORCE)
endif()

find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)

# docs/spec/18-boot-self-test.md, SELF-5. On by default: there is no release path yet,
# and a diagnostic that only runs when someone remembers to ask for it decays. Turn it
# off for a release image; nothing ABI-visible moves either way.
option(PSX_SELF_TEST "Build the boot self-test into the image" ON)

set(PSX_ROM_SIZE 524288)
set(PSX_ROM_BASE 0xBFC00000)
set(PSX_LINK_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/src/link/bios.ld")

# FONT-3: the Shift-JIS glyphs are generated, not committed. tools/makefont.py reads a
# vendored, freely-licensed BDF and emits the two blocks in FONT-2's index order; the
# reference's own glyphs are artwork and docs/clean-room-policy.md rule 3 forbids copying
# them. licenses/README.md records the provenance.
set(PSX_FONT_BIN "${CMAKE_CURRENT_BINARY_DIR}/font.bin")
add_custom_command(
    OUTPUT "${PSX_FONT_BIN}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/makefont.py"
            --quiet
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/mplus_j12r.bdf"
            "${PSX_FONT_BIN}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/makefont.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/mplus_j12r.bdf"
    COMMENT "Generating the Shift-JIS glyph blocks")
add_custom_target(psx_font DEPENDS "${PSX_FONT_BIN}")

# SCR-7: the commit the image is built from, stamped on EVERY build rather than at
# configure time -- a configure-time stamp goes stale the moment the tree moves on, and the
# boot screen prints this. makestamp.py rewrites the header only when the value changes, so
# an unchanged hash costs no rebuild.
add_custom_target(psx_build_stamp ALL
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/makestamp.py"
            "${CMAKE_CURRENT_BINARY_DIR}/psx_build_stamp.h"
            "${CMAKE_CURRENT_SOURCE_DIR}"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/psx_build_stamp.h"
    COMMENT "Stamping the build with its commit")

add_executable(bios.elf
    src/boot/reset.S
    src/boot/rom_version.S
    src/boot/post.S
    src/boot/cache.S
    src/boot/syscall_install.S
    src/boot/a0_master.S
    src/boot/tty_device.cpp
    src/boot/printf.cpp
    src/boot/tty_rom_shim.cpp
    src/boot/system_info_rom_shim.cpp
    src/boot/io_abort.cpp
    src/boot/serial_console.cpp
    src/boot/serial_rom_shim.cpp
    src/boot/card_directory.cpp
    src/boot/card_dir_rom_shim.cpp
    src/boot/font_data.S
    src/boot/loader.cpp
    src/boot/loader_rom_shim.cpp
    src/boot/exec.S
    src/boot/boot_tail.cpp
    src/boot/boot_shell.cpp
    src/boot/boot_screen.cpp
    src/boot/boot_screen_rom_shim.cpp
    src/boot/boot_screen_text.cpp
    src/boot/boot_shell_rom_shim.cpp
    src/boot/warm_boot.S
    src/boot/gpu.cpp
    src/boot/gpu_rom_shim.cpp
    src/boot/gpu_self_test.cpp
    src/boot/cdrom_irq.cpp
    src/boot/cdrom_cmd.cpp
    src/boot/cdrom_rom_shim.cpp
    src/boot/cdrom_fs.cpp
    src/boot/cdrom_fs_rom_shim.cpp
    src/kernel/vectors.S
    src/kernel/tables.S
    src/kernel/exception.S
    src/kernel/a0_adjust.S
    src/kernel/exception_entry.S
    src/kernel/pad_patch_surface.S
    src/kernel/exception_state.cpp
    src/kernel/exception_chain_table.cpp
    src/kernel/event_table.cpp
    src/kernel/thread_table.cpp
    src/kernel/syscall_shim.cpp
    src/kernel/interrupt_shim.cpp
    src/kernel/rcnt_shim.cpp
    src/kernel/defint_shim.cpp
    src/kernel/device_shim.cpp
    src/kernel/table_publish.cpp
    src/kernel/file_shim.cpp
    src/kernel/console_shim.cpp
    src/kernel/card_shim.cpp
    src/kernel/pad_shim.cpp
    src/kernel/font_shim.cpp
    src/kernel/printf_thunk.S
    src/kernel/kernel_init.cpp
    src/kernel/self_test.cpp
    src/lib/mem.cpp
    src/lib/string.cpp
    src/lib/ctype.cpp
    src/lib/convert.cpp
    src/lib/heap.cpp
    src/lib/random.cpp
    src/lib/sort.cpp
    src/lib/exception_chain.cpp
    src/lib/event.cpp
    src/lib/thread.cpp
    src/lib/syscall.cpp
    src/lib/interrupt.cpp
    src/lib/rcnt.cpp
    src/lib/defint.cpp
    src/lib/device.cpp
    src/lib/file.cpp
    src/lib/console.cpp
    src/lib/console_ring.cpp
    src/lib/font.cpp
    src/lib/kernel_heap.cpp
    src/lib/card.cpp
    src/lib/port_node.cpp
    src/lib/pad.cpp
    src/lib/stdio.cpp
    src/lib/system_cnf.cpp
    src/lib/system_info.cpp
    src/lib/setjmp.S)

target_include_directories(bios.elf PRIVATE include)

# Selects the ROM-placement attribute in <psx/rom_section.hpp>. tests/ leaves it
# undefined so the same sources build natively.
target_compile_definitions(bios.elf PRIVATE PSX_TARGET=1)

# src/boot/font_data.S includes the generated blocks with .incbin, which searches the
# assembler's include path -- so the build directory goes on it rather than the path being
# baked into the source.
add_dependencies(bios.elf psx_font psx_build_stamp)
target_include_directories(bios.elf PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
set_source_files_properties(src/boot/font_data.S PROPERTIES
    OBJECT_DEPENDS "${PSX_FONT_BIN}")
if(PSX_SELF_TEST)
  target_compile_definitions(bios.elf PRIVATE PSX_SELF_TEST=1)
endif()

target_compile_options(bios.elf PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-Wall>
    $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)

# Plain ld flags: the toolchain file invokes ld.lld directly, not via the driver.
#
# --nmagic disables page-alignment between output sections. Without it lld pads
# segments to the MIPS default page size and the raw image blows past 512 KiB.
target_link_options(bios.elf PRIVATE
    -T "${PSX_LINK_SCRIPT}"
    --nmagic
    -Map=$<TARGET_FILE:bios.elf>.map)

set_target_properties(bios.elf PROPERTIES LINK_DEPENDS "${PSX_LINK_SCRIPT}")

# Flatten the ELF to the raw 512 KiB image an emulator or a flash tool expects.
# --pad-to takes a load address, hence ROM base plus size.
math(EXPR PSX_ROM_END "${PSX_ROM_BASE} + ${PSX_ROM_SIZE}" OUTPUT_FORMAT HEXADECIMAL)

add_custom_command(TARGET bios.elf POST_BUILD
    COMMAND "${PSX_OBJCOPY}" -O binary
            --pad-to=${PSX_ROM_END} --gap-fill=0
            $<TARGET_FILE:bios.elf> "${CMAKE_BINARY_DIR}/bios.bin"
    COMMAND "${CMAKE_COMMAND}"
            -DIMAGE=${CMAKE_BINARY_DIR}/bios.bin
            -DEXPECTED_SIZE=${PSX_ROM_SIZE}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check-image-size.cmake"
    # Enforce the docs/spec requirements the link script cannot see -- table
    # contents, dispatcher encodings, ROM-residency of flushCache.
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/checkimage.py"
            $<TARGET_FILE:bios.elf> "${CMAKE_BINARY_DIR}/bios.bin"
    BYPRODUCTS "${CMAKE_BINARY_DIR}/bios.bin"
    COMMENT "Producing bios.bin (${PSX_ROM_SIZE} bytes)"
    VERBATIM)

# Not part of ALL: the archive is named after the commit, so building it on every
# incremental build would leave one zip per commit in the build directory.
add_custom_target(dist
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/makedist.py"
            "${CMAKE_BINARY_DIR}/bios.bin"
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${PROJECT_VERSION}"
            "${CMAKE_BINARY_DIR}"
    DEPENDS bios.elf
    COMMENT "Packing bios.bin and its licences"
    VERBATIM)
