# Specification: Exception Chain Registration

Derived from `docs/analysis/12-exception-chains.md`. Covers only adding and removing
chain nodes; what the nodes do is the event model's job.

## CHAIN-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(02h)` | `SysEnqIntRP` | `int32_t (int32_t priority, PsxExcNode* node)` |
| `C0(03h)` | `SysDeqIntRP` | `PsxExcNode* (int32_t priority, PsxExcNode* node)` |

## CHAIN-2: Node layout

| Offset | Field |
| --- | --- |
| `0x0` | `next` |
| `0x4` | `handler` |
| `0x8` | `verifier` |

Observable, since software allocates its own nodes and the handler walks them. Nodes
are **caller-owned**: neither function allocates or frees, so the storage must outlive
the registration.

`SysEnqIntRP` writes only `next`. `handler` and `verifier` are the caller's to fill in
before registering, and neither function ever reads them.

### CHAIN-2a: A chain table entry is eight bytes, not four

Four chains of `{first, reserved}`, and `src/kernel/exception_entry.S` has always walked
them with `PSX_EXC_CHAIN_STRIDE`. The registration functions have to agree, and the C++
type is what makes them: a table indexed as an array of `PsxExcNode*` strides four bytes,
so `SysEnqIntRP(1, n)` writes chain `0`'s reserved word and `SysEnqIntRP(2, n)` writes
chain `1`'s head.

That is not hypothetical -- it is what the implementation did until `DIR-14` was chased
down. Nothing noticed for eleven groups because **every caller but one used priority `0`**,
where the two strides agree. The memory card is the exception: its scheduler node asks for
chain `2` and its transfer node for chain `1`, so the transfer node was never in a chain
the walk visits and no transfer could ever advance past its first step.

The reserved word is never read or written by either function. `PsxExcChain` and a
`static_assert` against the assembly's stride are how this is kept true.

## CHAIN-3: `SysEnqIntRP` pushes onto the front

```
node->next = table[priority]
table[priority] = node
return 0
```

Returns 0 unconditionally — there is no failure path and no return value worth
checking.

Front insertion is the ordering contract: **the most recently registered node in a
chain is consulted first.** With the handler visiting every node of every chain
(`EXC-6`), the complete order is chain 0 newest-first, then chain 1, and so on. Code
that needs to be asked before another handler at the same priority must register after
it.

Appending instead would silently reverse that, so this is not an implementation
detail.

## CHAIN-4: `SysDeqIntRP` unlinks and returns the node

```
walk the chain from table[priority], tracking prev
if node is found:  *prev = node->next;  return node
otherwise:                              return nullptr
```

The removed node's own `next` is left as it was. Callers that re-register a node do not
need to clear it, since `SysEnqIntRP` overwrites it.

### CHAIN-4a: Do not transcribe the reference's dead code

The reference contains two `lw` instructions that load `prev` from an uninitialised
stack word, which would make the unlink write through a garbage pointer. Both are
provably unreachable — see the analysis for the reasoning — and are spill-reload
leftovers on paths the optimiser eliminated.

Implement the algorithm above, not the instruction sequence. Copying the disassembly
literally would import a defect that cannot fire in the reference but might in a
recompilation.

## CHAIN-5: No validation

Neither function checks anything:

- `priority` is not bounds-checked. `SysEnqIntRP(4, node)` writes past the four-entry
  table. Reproduced — a caller passing an out-of-range priority corrupts memory on the
  console too, and clamping would silently change where a node lands.
- `node` is not checked for null. `SysEnqIntRP(0, nullptr)` writes to address `0`.
- No check that a node being enqueued is not already in a chain. Doing so builds a
  cycle, and the handler's walk does not terminate.

## CHAIN-6: The table pointer

Both functions reach the table through `*(0x00000100)`. The reference reads it via the
kseg1 alias while the handler reads it via kuseg; on this machine ordinary RAM loads are
uncached either way, so the choice is immaterial and either is acceptable.

## CHAIN-7: Host-testable, with the address read factored out

The list manipulation is pointer arithmetic and belongs in portable C++. The one
target-specific part — resolving the table pointer out of low memory — is a single
accessor in its own translation unit, so `tests/` can supply its own table and exercise
the logic natively.

That split is deliberate: it keeps a testing hook out of the logic itself, and the
accessor is small enough to verify by reading.

## Requirements summary

| ID | Requirement |
| --- | --- |
| CHAIN-1 | Two functions at the listed slots. |
| CHAIN-2 | Node is `{next, handler, verifier}`; caller-owned; only `next` is written. |
| CHAIN-2a | A table entry is eight bytes; the registration functions and the assembly walk share the stride. |
| CHAIN-3 | `SysEnqIntRP` pushes front and returns 0; newest node runs first. |
| CHAIN-4 | `SysDeqIntRP` unlinks and returns the node, or null if absent. |
| CHAIN-4a | Implement the algorithm, not the reference's unreachable spill-reloads. |
| CHAIN-5 | No bounds check, no null check, no cycle check. |
| CHAIN-6 | Table reached through `*(0x100)`. |
| CHAIN-7 | Logic in portable C++; the low-memory read factored into its own unit. |
