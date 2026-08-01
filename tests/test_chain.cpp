// Tests for docs/spec/10-exception-chains.md.

#include "chain_table_stub.hpp"

#include <psx/exception_chain.hpp>

#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

int32_t verifierA() { return 1; }
int32_t verifierB() { return 2; }
void handlerA(int32_t) {}

PsxExcNode makeNode() {
  PsxExcNode n{};
  n.handler = handlerA;
  n.verifier = verifierA;
  return n;
}

// Walk a chain into a caller-supplied array, so tests can assert visit order.
int collect(int priority, PsxExcNode** out, int max) {
  int n = 0;
  for (PsxExcNode* cur = g_testChains[priority].first; cur != nullptr && n < max;
       cur = cur->next) {
    out[n++] = cur;
  }
  return n;
}

// -- CHAIN-3: push front ------------------------------------------------------

void testEnqueueOrder() {
  resetTestChains();

  PsxExcNode first = makeNode();
  PsxExcNode second = makeNode();
  PsxExcNode third = makeNode();

  expect(psxSysEnqIntRP(0, &first) == 0, "CHAIN-3: SysEnqIntRP returns 0");
  psxSysEnqIntRP(0, &second);
  psxSysEnqIntRP(0, &third);

  PsxExcNode* order[4];
  const int n = collect(0, order, 4);
  expect(n == 3, "three nodes are in the chain");
  // Newest first -- appending instead would reverse the order handlers see events in.
  expect(order[0] == &third && order[1] == &second && order[2] == &first,
         "CHAIN-3: the most recently registered node is first");
}

void testEnqueueLeavesPayloadAlone() {
  resetTestChains();

  PsxExcNode node{};
  node.handler = handlerA;
  node.verifier = verifierB;
  psxSysEnqIntRP(1, &node);

  // CHAIN-2: only `next` is written.
  expect(node.handler == handlerA, "CHAIN-2: handler is untouched");
  expect(node.verifier == verifierB, "CHAIN-2: verifier is untouched");
  expect(node.next == nullptr, "next is the previous head, here null");
}

void testChainsAreIndependent() {
  resetTestChains();

  PsxExcNode a = makeNode();
  PsxExcNode b = makeNode();
  psxSysEnqIntRP(0, &a);
  psxSysEnqIntRP(3, &b);

  expect(g_testChains[0].first == &a, "chain 0 holds its own node");
  expect(g_testChains[1].first == nullptr, "chain 1 stays empty");
  expect(g_testChains[2].first == nullptr, "chain 2 stays empty");
  expect(g_testChains[3].first == &b, "chain 3 holds its own node");
}

// CHAIN-2a: the byte offsets, not just the array indices. This is the one the type
// system could not be trusted for -- indexing the table as an array of PsxExcNode*
// walked four bytes per chain where src/kernel/exception_entry.S walks eight, so a node
// registered on chain 1 landed in chain 0's reserved word and was never consulted. Only
// the memory card used a chain other than 0, and only on a CPU (DIR-14).
void testChainStrideMatchesTheWalk() {
  resetTestChains();

  PsxExcNode node[kTestChainCount];
  for (int32_t i = 0; i < kTestChainCount; ++i) {
    node[i] = makeNode();
    psxSysEnqIntRP(i, &node[i]);
  }

  const auto* words = reinterpret_cast<const PsxExcNode* const*>(g_testChains);
  for (int32_t i = 0; i < kTestChainCount; ++i) {
    expect(words[i * 2] == &node[i], "CHAIN-2a: chain i's head is at byte i * 8");
    expect(words[i * 2 + 1] == nullptr, "CHAIN-2a: the reserved word is untouched");
  }
}

// -- CHAIN-4: unlink ----------------------------------------------------------

void testDequeue() {
  resetTestChains();

  PsxExcNode a = makeNode();
  PsxExcNode b = makeNode();
  PsxExcNode c = makeNode();
  psxSysEnqIntRP(0, &a);   // chain becomes c -> b -> a after all three
  psxSysEnqIntRP(0, &b);
  psxSysEnqIntRP(0, &c);

  // Middle.
  expect(psxSysDeqIntRP(0, &b) == &b, "CHAIN-4: removing the middle returns it");
  PsxExcNode* order[4];
  expect(collect(0, order, 4) == 2 && order[0] == &c && order[1] == &a,
         "CHAIN-4: the chain closes over the removed node");

  // Head.
  expect(psxSysDeqIntRP(0, &c) == &c, "CHAIN-4: removing the head returns it");
  expect(g_testChains[0].first == &a, "CHAIN-4: the head advances");

  // Tail, leaving the chain empty.
  expect(psxSysDeqIntRP(0, &a) == &a, "CHAIN-4: removing the last returns it");
  expect(g_testChains[0].first == nullptr, "CHAIN-4: the chain is empty again");
}

void testDequeueAbsent() {
  resetTestChains();

  PsxExcNode present = makeNode();
  PsxExcNode absent = makeNode();
  psxSysEnqIntRP(2, &present);

  expect(psxSysDeqIntRP(2, &absent) == nullptr,
         "CHAIN-4: an absent node returns null");
  expect(g_testChains[2].first == &present, "CHAIN-4: the chain is unchanged");

  // Empty chain.
  expect(psxSysDeqIntRP(0, &absent) == nullptr,
         "CHAIN-4: dequeue from an empty chain returns null");

  // Present in a different chain than the one asked about.
  expect(psxSysDeqIntRP(1, &present) == nullptr,
         "CHAIN-4: the priority argument selects the chain searched");
  expect(g_testChains[2].first == &present, "CHAIN-4: ...and the node stays put");
}

void testDequeueLeavesNextAlone() {
  resetTestChains();

  PsxExcNode a = makeNode();
  PsxExcNode b = makeNode();
  psxSysEnqIntRP(0, &a);
  psxSysEnqIntRP(0, &b);   // b -> a

  psxSysDeqIntRP(0, &b);
  // CHAIN-4: the removed node's own next is not cleared. Re-registering overwrites it,
  // so nothing depends on it, but the behaviour is specified.
  expect(b.next == &a, "CHAIN-4: the removed node keeps its next pointer");

  // Re-registering fixes it up.
  psxSysEnqIntRP(0, &b);
  expect(b.next == &a && g_testChains[0].first == &b,
         "re-registering a removed node works");
}

void testReRegisterAcrossChains() {
  resetTestChains();

  PsxExcNode node = makeNode();
  psxSysEnqIntRP(0, &node);
  expect(psxSysDeqIntRP(0, &node) == &node, "removed from chain 0");
  psxSysEnqIntRP(3, &node);
  expect(g_testChains[0].first == nullptr && g_testChains[3].first == &node,
         "a node can move between chains");
}

}  // namespace

int main() {
  testEnqueueOrder();
  testEnqueueLeavesPayloadAlone();
  testChainsAreIndependent();
  testChainStrideMatchesTheWalk();
  testDequeue();
  testDequeueAbsent();
  testDequeueLeavesNextAlone();
  testReRegisterAcrossChains();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all exception chain checks passed\n");
  return 0;
}
