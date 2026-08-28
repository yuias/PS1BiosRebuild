# Host-native tests for the target-independent parts of the BIOS.
#
# A separate CMake project rather than a target in the main one: the main project
# is configured with a toolchain file that forces CMAKE_SYSTEM_NAME=Generic and
# cross-compiles for mipsel. A test binary has to run on the host, and one
# configure cannot hold both.
#
#   cmake -B build-tests tests
#   cmake --build build-tests
#   ctest --test-dir build-tests --output-on-failure
#
# Only sources that touch no hardware belong here. PSX_TARGET is deliberately not
# defined, which turns PSX_ROM_TEXT into a no-op.
#
# src/lib/setjmp.S is absent on purpose: it is R3000A assembly, so the host cannot
# build it. Its buffer layout and return values are verified statically instead --
# see tools/checkimage.py and docs/spec/08-setjmp-longjmp.md, JMP-6.

cmake_minimum_required(VERSION 3.28)

project(PS1BiosRebuildTests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

set(PSX_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

add_library(psx_lib STATIC
    "${PSX_ROOT}/src/lib/mem.cpp"
    "${PSX_ROOT}/src/lib/string.cpp"
    "${PSX_ROOT}/src/lib/ctype.cpp"
    "${PSX_ROOT}/src/lib/convert.cpp"
    "${PSX_ROOT}/src/lib/heap.cpp"
    "${PSX_ROOT}/src/lib/random.cpp"
    "${PSX_ROOT}/src/lib/sort.cpp"
    "${PSX_ROOT}/src/lib/exception_chain.cpp"
    "${PSX_ROOT}/src/lib/event.cpp"
    "${PSX_ROOT}/src/lib/thread.cpp"
    "${PSX_ROOT}/src/lib/syscall.cpp"
    "${PSX_ROOT}/src/lib/interrupt.cpp"
    "${PSX_ROOT}/src/lib/rcnt.cpp"
    "${PSX_ROOT}/src/lib/defint.cpp"
    "${PSX_ROOT}/src/lib/device.cpp"
    "${PSX_ROOT}/src/lib/file.cpp"
    "${PSX_ROOT}/src/lib/console.cpp"
    "${PSX_ROOT}/src/lib/console_ring.cpp"
    "${PSX_ROOT}/src/lib/font.cpp"
    "${PSX_ROOT}/src/lib/kernel_heap.cpp"
    "${PSX_ROOT}/src/lib/card.cpp"
    "${PSX_ROOT}/src/lib/port_node.cpp"
    "${PSX_ROOT}/src/lib/pad.cpp"
    "${PSX_ROOT}/src/lib/stdio.cpp"
    "${PSX_ROOT}/src/lib/system_cnf.cpp"
    "${PSX_ROOT}/src/lib/system_info.cpp"
    "${PSX_ROOT}/src/boot/card_directory.cpp"
    "${PSX_ROOT}/src/boot/loader.cpp"
    "${PSX_ROOT}/src/boot/gpu.cpp"
    "${PSX_ROOT}/src/boot/cdrom_irq.cpp"
    "${PSX_ROOT}/src/boot/cdrom_cmd.cpp"
    "${PSX_ROOT}/src/boot/cdrom_fs.cpp"
    "${PSX_ROOT}/src/boot/boot_shell.cpp"
    "${PSX_ROOT}/src/boot/boot_screen_text.cpp"
    "${PSX_ROOT}/src/boot/tty_device.cpp"
    "${PSX_ROOT}/src/boot/serial_console.cpp"
    "${PSX_ROOT}/src/boot/printf.cpp")
target_include_directories(psx_lib PUBLIC "${PSX_ROOT}/include")
target_compile_options(psx_lib PRIVATE -Wall -Wextra)

# The I/O stubs form one set: src/lib/device.cpp's diagnostics reach printf, which
# reaches putchar, which reaches write -- so a test that touches any of them needs all
# four substitutes. Linking them as a library keeps that coupling in one place.
# An OBJECT library, not STATIC: psx_lib's device.cpp calls into these and they call
# back into psx_lib, and a static archive would have to appear on the link line both
# before and after it. Objects are always pulled in, so the cycle stops mattering.
add_library(psx_io_stubs OBJECT
    device_stub.cpp
    file_stub.cpp
    console_stub.cpp
    printf_stub.cpp
    serial_stub.cpp)
target_include_directories(psx_io_stubs PRIVATE "${PSX_ROOT}/include")
target_compile_options(psx_io_stubs PRIVATE -Wall -Wextra)

add_executable(test_mem test_mem.cpp)
target_link_libraries(test_mem PRIVATE psx_lib)
target_compile_options(test_mem PRIVATE -Wall -Wextra)

add_executable(test_string test_string.cpp)
target_link_libraries(test_string PRIVATE psx_lib)
target_compile_options(test_string PRIVATE -Wall -Wextra)

add_executable(test_convert test_convert.cpp)
target_link_libraries(test_convert PRIVATE psx_lib)
target_compile_options(test_convert PRIVATE -Wall -Wextra)

add_executable(test_heap test_heap.cpp)
target_link_libraries(test_heap PRIVATE psx_lib)
target_compile_options(test_heap PRIVATE -Wall -Wextra)

add_executable(test_sort test_sort.cpp)
target_link_libraries(test_sort PRIVATE psx_lib)
target_compile_options(test_sort PRIVATE -Wall -Wextra)

# chain_table_stub.cpp stands in for src/kernel/exception_chain_table.cpp, which reads
# the table pointer out of low memory. See CHAIN-7.
add_executable(test_chain test_chain.cpp chain_table_stub.cpp)
target_link_libraries(test_chain PRIVATE psx_lib)
target_compile_options(test_chain PRIVATE -Wall -Wextra)

# event_table_stub.cpp stands in for src/kernel/event_table.cpp. Same reasoning as the
# chain stub: see EVT-8.
add_executable(test_event test_event.cpp event_table_stub.cpp)
target_link_libraries(test_event PRIVATE psx_lib)
target_compile_options(test_event PRIVATE -Wall -Wextra)

add_executable(test_thread test_thread.cpp thread_table_stub.cpp)
target_link_libraries(test_thread PRIVATE psx_lib)
target_compile_options(test_thread PRIVATE -Wall -Wextra)

add_executable(test_syscall test_syscall.cpp)
target_link_libraries(test_syscall PRIVATE psx_lib)
target_compile_options(test_syscall PRIVATE -Wall -Wextra)

add_executable(test_interrupt test_interrupt.cpp)
target_link_libraries(test_interrupt PRIVATE psx_lib)
target_compile_options(test_interrupt PRIVATE -Wall -Wextra)

add_executable(test_device test_device.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_device PRIVATE psx_lib)
target_compile_options(test_device PRIVATE -Wall -Wextra)

add_executable(test_file test_file.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_file PRIVATE psx_lib)
target_compile_options(test_file PRIVATE -Wall -Wextra)

add_executable(test_console test_console.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_console PRIVATE psx_lib)
target_compile_options(test_console PRIVATE -Wall -Wextra)

add_executable(test_card test_card.cpp card_stub.cpp chain_table_stub.cpp event_table_stub.cpp
    card_dir_stub.cpp pad_stub.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_card PRIVATE psx_lib)
target_compile_options(test_card PRIVATE -Wall -Wextra)

# PAD-9: pad_stub.cpp supplies psxKernelPrintf so PAD-7a's argument can be read back, so
# this one links the io stubs individually rather than taking printf_stub.cpp with them.
# FONT-5: one accessor is all the fake part is -- the map is arithmetic.
add_executable(test_font test_font.cpp font_stub.cpp)
target_link_libraries(test_font PRIVATE psx_lib)
target_compile_options(test_font PRIVATE -Wall -Wextra)

# KMEM-8: no hardware at all, so there is no stub -- the heap is an array in the test.
add_executable(test_kernel_heap test_kernel_heap.cpp)
target_link_libraries(test_kernel_heap PRIVATE psx_lib)
target_compile_options(test_kernel_heap PRIVATE -Wall -Wextra)

# LOAD-5a: psxExec is assembly and is not built here, so psxLoadExec is not linked either
# -- test_loader covers the two loads, the BSS zeroing and the name normalisation.
add_executable(test_loader test_loader.cpp loader_stub.cpp)
target_link_libraries(test_loader PRIVATE psx_lib)
target_compile_options(test_loader PRIVATE -Wall -Wextra)

# -- test_system_cnf covers the boot tail's parser (TAIL-7): hex-only values,
# first-match-wins, prefix matching, the BOOT split and the argument bound.
add_executable(test_system_cnf test_system_cnf.cpp)
target_link_libraries(test_system_cnf PRIVATE psx_lib)
target_compile_options(test_system_cnf PRIVATE -Wall -Wextra)

# SINF-3: two accesses only a CPU can make, so the stub is two functions.
add_executable(test_system_info test_system_info.cpp system_info_stub.cpp)
target_link_libraries(test_system_info PRIVATE psx_lib)
target_compile_options(test_system_info PRIVATE -Wall -Wextra)

# GPU-1a: the fake part is nine accessors and a recording printf, which is the whole of
# the group's hardware surface -- there is no state to stub.
add_executable(test_gpu test_gpu.cpp gpu_stub.cpp)
target_link_libraries(test_gpu PRIVATE psx_lib)
target_compile_options(test_gpu PRIVATE -Wall -Wextra)

add_executable(test_pad test_pad.cpp pad_stub.cpp pad_printf_stub.cpp card_stub.cpp
    chain_table_stub.cpp event_table_stub.cpp card_dir_stub.cpp device_stub.cpp
    file_stub.cpp console_stub.cpp serial_stub.cpp)
target_link_libraries(test_pad PRIVATE psx_lib)
target_compile_options(test_pad PRIVATE -Wall -Wextra)

# The directory layer drives the transport, so its own stub replaces the card rather
# than the port -- DIR-13's split, which leaves everything but seven calls portable.
add_executable(test_card_dir test_card_dir.cpp card_dir_stub.cpp card_stub.cpp
    chain_table_stub.cpp event_table_stub.cpp pad_stub.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_card_dir PRIVATE psx_lib)
target_compile_options(test_card_dir PRIVATE -Wall -Wextra)

# CDI-10: the whole of the CD-ROM's hardware surface is six accessors, a delay and three
# vector calls, so the fake part is all a host needs.
add_executable(test_cdrom test_cdrom.cpp cdrom_stub.cpp)
target_link_libraries(test_cdrom PRIVATE psx_lib)
target_compile_options(test_cdrom PRIVATE -Wall -Wextra)

# CDC-16: group 2 adds four accessors and two vector crossings to the same fake part, so
# the command interface needs no stub of its own.
add_executable(test_cdrom_cmd test_cdrom_cmd.cpp cdrom_stub.cpp)
target_link_libraries(test_cdrom_cmd PRIVATE psx_lib)
target_compile_options(test_cdrom_cmd PRIVATE -Wall -Wextra)

# CDF-19: the file system reaches the drive through eleven calls and TestEvent, so its
# stub is a fake DRIVE serving an ISO image rather than a fake part. psx_io_stubs comes
# with it because psxAddCdRomDevice registers a descriptor.
add_executable(test_cdrom_fs test_cdrom_fs.cpp cdrom_fs_stub.cpp
    $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_cdrom_fs PRIVATE psx_lib)
target_compile_options(test_cdrom_fs PRIVATE -Wall -Wextra)

# SHELL-8: the shell's seams are the file system's fake drive plus one of its own, so it
# links the same pair test_cdrom_fs does.
add_executable(test_boot_shell test_boot_shell.cpp cdrom_fs_stub.cpp
    boot_screen_stub.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_boot_shell PRIVATE psx_lib)
target_compile_options(test_boot_shell PRIVATE -Wall -Wextra)

# SCR-9: no stub at all -- the pure half touches no hardware and no vector.
add_executable(test_boot_screen test_boot_screen.cpp)
target_link_libraries(test_boot_screen PRIVATE psx_lib)
target_compile_options(test_boot_screen PRIVATE -Wall -Wextra)

add_executable(test_console_ring test_console_ring.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_console_ring PRIVATE psx_lib)
target_compile_options(test_console_ring PRIVATE -Wall -Wextra)

add_executable(test_serial test_serial.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_serial PRIVATE psx_lib)
target_compile_options(test_serial PRIVATE -Wall -Wextra)

add_executable(test_stdio test_stdio.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_stdio PRIVATE psx_lib)
target_compile_options(test_stdio PRIVATE -Wall -Wextra)

add_executable(test_printf test_printf.cpp $<TARGET_OBJECTS:psx_io_stubs>)
target_link_libraries(test_printf PRIVATE psx_lib)
target_compile_options(test_printf PRIVATE -Wall -Wextra)

add_executable(test_defint test_defint.cpp)
target_link_libraries(test_defint PRIVATE psx_lib)
target_compile_options(test_defint PRIVATE -Wall -Wextra)

add_executable(test_rcnt test_rcnt.cpp)
target_link_libraries(test_rcnt PRIVATE psx_lib)
target_compile_options(test_rcnt PRIVATE -Wall -Wextra)

add_test(NAME mem COMMAND test_mem)
add_test(NAME string COMMAND test_string)
add_test(NAME convert COMMAND test_convert)
add_test(NAME heap COMMAND test_heap)
add_test(NAME sort COMMAND test_sort)
add_test(NAME chain COMMAND test_chain)
add_test(NAME event COMMAND test_event)
add_test(NAME thread COMMAND test_thread)
add_test(NAME syscall COMMAND test_syscall)
add_test(NAME interrupt COMMAND test_interrupt)
add_test(NAME rcnt COMMAND test_rcnt)
add_test(NAME defint COMMAND test_defint)
add_test(NAME device COMMAND test_device)
add_test(NAME file COMMAND test_file)
add_test(NAME console COMMAND test_console)
add_test(NAME card COMMAND test_card)
add_test(NAME pad COMMAND test_pad)
add_test(NAME gpu COMMAND test_gpu)
add_test(NAME loader COMMAND test_loader)
add_test(NAME system_cnf COMMAND test_system_cnf)
add_test(NAME kernel_heap COMMAND test_kernel_heap)
add_test(NAME font COMMAND test_font)
add_test(NAME card_dir COMMAND test_card_dir)
add_test(NAME cdrom COMMAND test_cdrom)
add_test(NAME cdrom_cmd COMMAND test_cdrom_cmd)
add_test(NAME cdrom_fs COMMAND test_cdrom_fs)
add_test(NAME boot_shell COMMAND test_boot_shell)
add_test(NAME boot_screen COMMAND test_boot_screen)
add_test(NAME console_ring COMMAND test_console_ring)
add_test(NAME serial COMMAND test_serial)
add_test(NAME stdio COMMAND test_stdio)
add_test(NAME printf COMMAND test_printf)
add_test(NAME system_info COMMAND test_system_info)
