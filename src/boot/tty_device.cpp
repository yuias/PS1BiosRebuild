// The dummy console device: A0(99h).
//
// Implements docs/spec/23-console-and-init.md, CON-2 and CON-3.
//
// SYS-11a: this whole file is ROM-resident -- A0(99h) is an A-function, and so is the
// routine its descriptor points sixteen times at. Both must stay in ROM together, since
// a `jal` between them could not cross a region boundary.
//
// The descriptor is deliberately built in code rather than declared as a static: every
// entry holds the address of a function, and a 64-bit host cannot put one of those in a
// PsxTargetAddr. Building it means one accessor covers all sixteen.

#include <psx/console.hpp>

#include <psx/rom_section.hpp>

PSX_ROM_UNIT

extern "C" {

int32_t psxDummyDeviceOp() {
  // CON-2: `jr $ra; move $2, $zero` in the reference. No arguments read, nothing done,
  // and 0 is what FILE-5 reads as a successful open.
  return 0;
}

void psxFillDummyTtyDescriptor(PsxDevice* out) {
  const PsxTargetAddr op = psxDeviceOpAddr(&psxDummyDeviceOp);

  out->name = psxDeviceTextAddr("tty");
  // CON-2a: 0x01 and not 0x02, so isatty() on the console this installs is FALSE. The
  // serial console registers under the same name with 0x03. Not an oversight to fix.
  out->flags = 0x01;
  out->block_size = 1;
  out->description = psxDeviceTextAddr("CONSOLE");

  // CON-2c: all sixteen, never a null. FILE-2b's dispatch does not check.
  out->init = op;
  out->open = op;
  out->transfer = op;
  out->close = op;
  out->ioctl = op;
  out->read = op;
  out->write = op;
  out->erase = op;
  out->undelete = op;
  out->firstfile = op;
  out->nextfile = op;
  out->format = op;
  out->op40 = op;
  out->rename = op;
  out->deinit = op;
  out->op4C = op;
}

void psxAddDummyTtyDevice() {
  PsxDevice device;
  psxFillDummyTtyDescriptor(&device);
  // CON-3: through the B0 vector, not by name. DEV-4 copies the descriptor, so a local
  // is safe to pass.
  psxRomAddDevice(&device);
}

}  // extern "C"
