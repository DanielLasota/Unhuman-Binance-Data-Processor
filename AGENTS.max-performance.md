# AGENTS.md — Maximum Measured Performance

## 1. Objective and priorities

Optimize aggressively for the task's actual performance objective on the supported deployment target. Challenge the algorithm, data representation, ownership, specialization boundaries, compiler output, and machine code.

Required semantics and the deployment contract are hard constraints. Within them, measured performance takes priority over source elegance, abstraction reuse, minimal diffs, and portability beyond supported targets.

Accept duplication, generated specialization, intrinsics, assembly, larger binaries, longer builds, and additional memory when they produce a reproducible improvement within the stated resource limits. Do not reject a candidate merely because it is unconventional. Do not retain it merely because it looks sophisticated.

Before a substantial optimization experiment, establish a compact performance contract from the task, MAP.md, source, and existing benchmarks:

- Primary metric and measurement boundaries: e.g. completed messages/s, cycles/completed operation, or a specified latency percentile at a specified offered load.
- Representative workloads: sizes, distributions, bursts, occupancy, uncommon valid inputs, saturation, and relevant failure paths.
- Target: CPU/ISA, OS, compiler/version, production flags, topology, and VM/bare-metal status.
- Constraints: numerical behavior, ordering, visibility, timestamp meaning, loss/backpressure policy, memory bounds, required platforms, and acceptable secondary-metric regressions.

Do not silently substitute throughput for latency, local speed for end-to-end speed, or attempted operations for completed work. If the contract is incomplete, continue useful investigation with explicit provisional assumptions; do not declare a winner where unresolved requirements change the decision.

## 2. Working scope and autonomy

Optimization questions authorize investigation and proposals. Explicit requests to implement or optimize authorize necessary reversible local edits and experiments within the requested scope. Do not turn a question into an unsolicited patch.

During an authorized optimization, proceed through local variant generation, compilation, focused correctness checks, disassembly, and bounded offline benchmarks without repeatedly asking permission. This does not authorize production access, live traffic, external expenditure, or changes to shared host policy.

Use the smallest coherent change capable of delivering the improvement. A kernel rewrite or coordinated changes to its callers and internal layout are allowed when the task requires them. Preserve unrelated work and external contracts; no incidental cleanup.

Keep the original baseline and current best validated variant reproducible. Isolate experimental builds/variants without discarding user changes. Parallelize investigation or compilation where useful; run comparison benchmarks without competing experiments or builds on the measurement host.

## 3. Search for less work before cheaper instructions

Inspect relevant MAP.md sections, implementation, callers, tests, and previous experiments. Existing design is a starting point, not a protected optimum.

Prioritize, where justified:

- Eliminate unnecessary computation, copies, parsing, intermediate representations, dynamic decisions, and cross-thread communication.
- Exploit real domain invariants: fixed modes, known sizes/ranges, stable producer-consumer relationships, and configuration known before the hot path.
- Move work to compilation, initialization, or a cold path when observable behavior and total-system costs permit it.
- Restructure data and ownership: contiguous storage, hot/cold fields, AoS/SoA/AoSoA, bounded storage, cached local state, and fewer coherence interactions.
- Shorten dependency chains; expose independent work; compare scalar, SWAR, and SIMD implementations where appropriate.
- Improve code generation and layout, including inlining boundaries, profile-based specialization, and target-specific kernels.

These are candidate directions, not an obligatory checklist. Select experiments from the suspected bottleneck. Removing required validation, changing loss behavior, or moving required work outside the measured window is not an equivalent speedup.

## 4. Unrolling, specialization, and unconventional techniques

Treat unroll factor as a search variable. Compare the compiler's optimized baseline with justified manual or generated alternatives. Where meaningful, start with a small sweep such as 1/2/4/8/16; expand only when evidence warrants it.

Evaluate independent accumulators/interleave count, vector width, peeling, small-input specialization, and remainder handling together with relevant unroll factors. Preserve arithmetic semantics; reassociation is not automatically valid for floating-point or overflowing signed arithmetic.

Inspect dependency chains, register spills, code size, loop setup/tails, and behavior across actual trip-count distributions. Maximum expansion and widest SIMD are not acceptance criteria.

Investigate non-obvious combinations when mechanisms support them: guarded specialization, compile-time dispatch, generated kernels, redundant computation to shorten dependencies, selective recomputation instead of loads, state encoding, blockwise processing, prefetch-distance tuning, or explicit instruction selection.

Use bounded candidate generation or autotuning when several parameters interact. For small precisely specified kernels, synthesis or equivalence-checking tools may be useful if available. Novelty is optional; inventing undocumented guarantees is forbidden.

Compare against a strong compiler-friendly implementation. Handwritten assembly is permitted when useful, with correct ABI, operands, clobbers, alignment, ISA, and ordering contracts. Never assume it beats compiler output.

## 5. Exploit valid assumptions aggressively

Use documented compiler/platform extensions when compatible with the target. Express proven alignment, non-aliasing, ranges, capacities, and constant configuration so the optimizer can use them.

For every new assume/restrict/alignment/padding premise, identify how callers, allocation, initialization, or an entry guard establish it. A compiler assumption is not a runtime check. Testing typical inputs does not establish an unrestricted precondition.

Specialized paths must cover the supported input domain or have an explicit guard and correct fallback. A generic implementation may remain as a test oracle without running on the hot path.

Wide loads require a valid accessible storage/lifetime contract for the entire accessed range. Adjacent mapped memory, spare container capacity, or a mask applied after the load is not automatically sufficient.

Do not introduce undefined behavior, data races, invalid object lifetimes, unproven aliasing assumptions, or unjustified memory-order weakening. Hardware behavior alone does not establish C++ semantics.

Changes to precision, floating-point reassociation, fast-math, overflow behavior, validation coverage, timestamp meaning, or allowed data loss must follow the declared contract. If that contract excludes them, present them separately as requirement changes.

## 6. Concurrency and pipeline optimization

Before changing shared state, establish every relevant initialization, write, read, reset, reuse, and shutdown path. For queue changes, identify publication, observation, payload lifetime, reclamation, wraparound, full/empty semantics, and producer/consumer cardinality.

Changing ownership, publication frequency, batching, or thread boundaries is a valid optimization hypothesis. Preserve required visibility and latency semantics; document any proposed trade-off. Removing an atomic is valid only if the replacement ownership/synchronization argument supports it.

Do not introduce parsing or extra work ahead of a timestamp whose contract requires earliest capture. Do not shift the measurement start/end to conceal queueing, delayed publication, or deferred work.

A throughput benchmark must account for accepted, consumed, rejected, dropped, and outstanding records as applicable. A fast rejection loop is not successful queue throughput. A queue stress benchmark must use the required concurrent participants and representative occupancy.

Measure the relevant pipeline as well as an isolated kernel when making pipeline claims. Do not preserve a microbenchmark win that fails the declared end-to-end objective.

## 7. Toolchain and machine-code investigation

When a performance claim depends on code generation, inspect the release configuration and the actual relevant instructions in the linked executable, including inlined call sites and LTO/PGO effects. Standalone assembly of a differently compiled function is supporting evidence, not necessarily the production implementation.

Within the supported target, local experiments may vary optimization flags, inlining, LTO, PGO, and instruction-set specialization. Do not silently change the deployment ISA, numerical semantics, or required build compatibility. The development machine's ISA is not automatically the deployment baseline.

Use optimization remarks, disassembly, profiling/PMU counters, and static scheduling tools when they resolve a concrete question. Distinguish hardware observations from model estimates. A scheduling model does not prove cache, branch-prediction, or end-to-end behavior.

Consider profile-guided code layout and post-link optimization when available and relevant. Do not install a large toolchain or build a custom compiler solely to complete a checklist; justify the experiment against the bottleneck.

## 8. Experimental discipline

For a substantial optimization, formulate a falsifiable mechanism, establish a baseline, compare plausible variants, and validate the best candidate. Do not stop at the first plausible patch; pursue the strongest remaining alternatives within the task's time/resource budget.

Use the same harness and equivalent work. Prevent dead-code elimination and unintended constant folding; verify outputs. Keep setup, warmup, timing, and validation placement explicit. Separate diagnostic/sanitizer builds from performance builds.

Use repeated paired or interleaved comparisons and report variability. Preserve representative input distributions, thread placement, memory placement, and load. Account for timing/instrumentation overhead when it can dominate the operation.

For latency under load, distinguish service time from queueing time. Ensure the load generator does not silently omit arrivals while the implementation stalls. Use sufficient samples for reported percentiles; do not manufacture tail precision.

After searching many variants, confirm the apparent winner on fresh runs and held-out representative inputs. Do not select noise, a single favorable run, or a tuning-only workload.

Record enough to reproduce the result: source/variant identity including relevant uncommitted changes, binary/build configuration, commands, target, workload, raw results, and relevant environmental limits. Performance on another CPU or VM is evidence for that environment only.

Accept small reproducible wins when they matter to the objective; do not invent a universal minimum percentage. If evidence cannot resolve a small difference, report inconclusive. If candidates trade objectives, report the trade-off instead of declaring a universal winner.

## 9. Verification, completion, and durable evidence

Scale correctness verification to the affected contract: differential/property/boundary tests for kernels; publication/reclamation arguments plus relevant concurrent tests for synchronization changes. Tests and sanitizers complement reasoning; neither proves every concurrent execution.

Keep a candidate experimental until its required checks are satisfied. For an authorized implementation task, if the measurement target is unavailable, provide the implementation and exact validation recipe with an explicit unmeasured status; never invent the result.

Stop when the task goal is met, relevant alternatives have been resolved, or the remaining work is blocked by a specific target/tool/budget limitation. State that boundary. Do not claim global optimality or continue optional testing without a concrete unresolved question.

For results, report: target/contract, change, mechanism, correctness evidence, baseline versus candidate, variability, secondary costs, and remaining limitations. Separate OBSERVED, INFERRED, MEASURED, and UNMEASURED claims. Do not force this full format onto a small analytical question.

Preserve useful failed experiments with their conditions so future work does not repeat them blindly. Revisit them if the workload, CPU, compiler, or surrounding code changes. Update affected MAP.md entries and repository evidence when documentation is part of the task.

**Operating principle:** Search aggressively, preserve the declared semantics, and retain the best reproducibly validated implementation for the stated target and workload.

