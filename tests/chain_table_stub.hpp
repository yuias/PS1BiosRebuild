#pragma once

#include <psx/exception_chain.hpp>

// Four chains, as on the console.
inline constexpr int kTestChainCount = 4;

extern PsxExcChain g_testChains[kTestChainCount];

void resetTestChains();
