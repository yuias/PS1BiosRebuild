// The chain table's address, for the target build.
//
// Implements docs/spec/10-exception-chains.md, CHAIN-6 and CHAIN-7.
//
// Separated from the list logic in src/lib/exception_chain.cpp so that file stays
// portable. tests/ links its own definition of this function against a local table.

#include <psx/exception_chain.hpp>

#include <psx/hardware.inc>

extern "C" PsxExcChain* psxExcChainTable() {
  // Through the uncached alias, as the reference's registration functions do. Immaterial
  // on this machine -- the R3000A caches no RAM data -- but it costs nothing to match.
  auto* slot = reinterpret_cast<PsxExcChain* volatile*>(
      PSX_KSEG1_BASE + PSX_EXC_CHAIN_TABLE_PTR);
  return const_cast<PsxExcChain*>(*slot);
}
