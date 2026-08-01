// Host-side definition of psxExcChainTable().
//
// The target reads the table pointer out of low memory (see
// src/kernel/exception_chain_table.cpp); here it comes from a local array the tests can
// inspect and reset. This is why CHAIN-7 puts that accessor in its own translation unit:
// the list logic under test has no idea which one it is linked against.

#include "chain_table_stub.hpp"

PsxExcChain g_testChains[kTestChainCount] = {};

extern "C" PsxExcChain* psxExcChainTable() { return g_testChains; }

void resetTestChains() {
  for (auto& chain : g_testChains) {
    chain.first = nullptr;
    chain.reserved = nullptr;
  }
}
