Vendoring quickjs-ng v0.18.0 for UE 5.8 / MSVC 14.44 itself needed no patch:
warnings that upstream's own code trips under UE's default warning level are
relaxed at the module level in QuickJSLib.Build.cs instead of by editing
upstream/ in place.

The creator-script sandbox did need source changes. UnrealBuildTool compiles
upstream/ as-is and applies nothing from this folder, so each patch below is
ALREADY APPLIED in upstream/; the .patch file is the replayable record of it.
Every changed hunk in upstream/ carries a "MANTLE" comment, so
`grep -n MANTLE upstream/*.c upstream/*.h` lists all of them.
Never change upstream/ without adding or updating a patch here.

To re-vendor: copy the new upstream tag over upstream/ (see ../VERSION), then
replay each patch in order from the mantle repository root. This folder is the home;
the MantleCore plugin's Source/ThirdParty/QuickJSLib is a copy, brought up to date
afterwards with python tools/copies/check_copies.py --sync:

    git apply --directory=client/Source/ThirdParty/MantleGameQuickJSLib/upstream \
        client/Source/ThirdParty/MantleGameQuickJSLib/patches/<name>.patch

If a hunk no longer applies, re-read what it guards (below) against the new
upstream code rather than forcing it.

0001-mantle-386-deny-string-codegen-and-poll-array-loops.patch   (#386)

  1. JS_MantleDenyStringCodeGeneration(ctx) (quickjs.h, quickjs.c): a
     one-way, per-context switch checked in JS_EvalObject, the single funnel
     for every string-to-code request running JS can make -- direct eval,
     indirect eval, and js_function_constructor, which backs Function,
     GeneratorFunction, AsyncFunction and AsyncGeneratorFunction. Deleting
     global names cannot close this: the generator/async constructors are
     reachable from any function literal via
     Object.getPrototypeOf(...).constructor. The embedder's own JS_Eval /
     JS_Eval2 calls (module compile, static imports, preludes) go through
     JS_EvalThis2 -> JS_EvalInternal, never JS_EvalObject, so they keep
     working in a denied context. quickjs-ng has no host hook for this
     (no HostEnsureCanCompileStrings equivalent), and JS_AddIntrinsicEval
     cannot be left out because it also installs the parser the embedder's
     JS_Eval needs. Upstream would want a general hook instead of this
     Mantle-named switch.

  2. js_poll_interrupts() at the top of every Array.prototype loop that walks
     a caller-controlled array-like length and may do no allocation and no
     call back into JS per iteration (holes, or writes dropped by a typed
     array on the prototype chain), so the interrupt handler -- the only CPU
     limit on creator scripts -- still runs: join (and toString /
     toLocaleString through it), concat, fill, reverse, slice and splice,
     flat / flatMap, sort (collection and trailing delete), and
     JS_CopySubArray (shift, unshift, splice, copyWithin). This is the same
     one-poll-per-element pattern upstream already uses in every, some,
     forEach, map, filter, reduce, find, includes, indexOf and lastIndexOf
     (for the last three, upstream polls only in their generic branch; 0002
     adds the fast-array branch), and could reasonably go upstream.
     Deliberately left alone: loops that allocate proportional memory before
     or while iterating (with, toReversed, toSpliced, toSorted, Array.from,
     String.prototype.repeat / padStart / padEnd, typed-array methods, whose
     length is backed by an allocated buffer) are bounded by the runtime
     memory limit; loops that call JS per element already poll inside
     JS_CallInternal.

0002-mantle-492-charge-unpolled-native-scans.patch   (#492)

  Native scans reachable from creator scripts did linear or quadratic work
  inside one call while reaching the interrupt handler rarely or never, so
  one call -- or a JS loop repeating a linear one, which polls only once per
  call -- could burn server CPU far past the instruction budget. Polling once
  per outer iteration is not enough (1e5 keys = 1e5 polls = 10 handler calls
  for 5e9 comparisons), so the scans themselves are charged: one poll per
  element or comparison, the count the equivalent hand-written JS loop pays.

  1. js_mantle_charge_interrupts(ctx, units): exactly equivalent to calling
     js_poll_interrupts() 'units' times, without a per-unit branch, for scans
     too tight to poll per step.

  2. js_proxy_get_own_property_names (the Proxy ownKeys trap result, behind
     Reflect.ownKeys, Object.keys, for-in and friends): one poll per element
     of the trap's returned array-like; the O(len^2) duplicate check charges
     i per key before find_prop_key(tab, i); the non-configurable /
     non-extensible target check charges len per target key before
     find_prop_key(tab, len).

  3. JS_JSONStringify with a replacer array: one poll per replacer element
     (a hole-only array of length 2^32-1 is otherwise a long unpolled loop).
     Its O(n^2) de-duplication goes through js_array_includes(), item 4.

  4. Array.prototype.includes / indexOf / lastIndexOf: one poll per element
     in the fast-array branch too, as upstream already does in the generic
     branch. This also covers JSON.stringify's replacer de-duplication and
     its cycle check on the nesting stack.

  5. String.prototype.indexOf / lastIndexOf / includes / startsWith /
     endsWith: the naive search compares the needle at every position, so a
     needle that keeps almost matching ('a'.repeat(1e6) searched for
     'a'.repeat(5e5) + 'b') is O(len * needle) in one call. Each position is
     charged before its comparison: the needle length if its first character
     matches (string_cmp() may walk the whole needle), otherwise 1.

  6. string_indexof(), behind String.prototype.split, replace and replaceAll
     with a string pattern: now takes ctx, charges each character scan plus
     the needle length before each candidate comparison, and returns -2 with
     the interrupt pending; both callers turn -2 into their exception path.

  7. %TypedArray%.prototype.indexOf / lastIndexOf / includes: the scanned
     element count is charged once after the scan (k ends where the scan
     stopped; the memchr branch now leaves k there too). After the fact on
     purpose, so memchr and the typed loops stay tight: one scan is bounded
     by the buffer, which the memory limit bounds; the repeat-from-JS case
     is what needed the charge.

  8. The interrupt period: JS_INTERRUPT_COUNTER_INIT (quickjs.c) and
     libregexp.c's INTERRUPT_COUNTER_INIT go from 10000 to 1000 polls,
     published as JS_MANTLE_INTERRUPT_COUNTER_INIT in quickjs.h together
     with JS_MANTLE_INTERRUPTS_PER_BUDGET_UNIT (10). Other linear natives
     that do proportional work per call without searching (copies, fills,
     joins, string comparisons and conversions) are deliberately not charged
     per element -- there are too many to patch one by one. Mantle's handler
     (MantleQuickJS.cpp) instead also checks the wall clock and stops a call
     once its CPU charge exceeds the script's rolling-budget headroom, and
     that check is only as prompt as the handler is frequent: a loop of 4 MiB
     typed-array copies costs ~0.5 ms per ~3 polls, so at 10000 polls the
     stop could land seconds past the deadline; at 1000 it lands within
     ~0.2 s. The cost is one handler call (a counter bump, a compare and a
     clock read, ~20-30 ns) per 1000 polls, under 1% even for the tightest
     bytecode loop; 100 would tighten the bound another 10x for several
     percent on every script, which the per-element charges above make
     unnecessary for searches. Every handler that counts calls against a
     budget (MantleQuickJS.cpp, and the TypeScript compiler budget in
     MantleQuickJSRuntime.cpp) multiplies its limit by
     JS_MANTLE_INTERRUPTS_PER_BUDGET_UNIT, so each budget still means the
     same number of polls.

  Results and error messages are unchanged; only the interrupt handler is
  reached sooner. Deliberately left alone: the algorithms themselves (a
  hash-based de-duplication or a linear-time string search would be a
  larger divergence from upstream).

0003-mantle-keep-interrupting-and-drop-jobs.patch

  1. __js_poll_interrupts(): when the interrupt handler says stop, the
     context's poll counter goes to 0 instead of back to a full period, so
     the next poll asks the handler again. "interrupted" cannot be caught by
     script, but a few natives turn any exception into a promise rejection
     (js_promise_constructor, js_promise_resolve_thenable_job, module
     evaluation). In `for(;;) new Promise(() => { for(;;){} })` the inner loop
     used up every period, so the outer loop was never the one interrupted
     and the script ran forever. A handler that says stop once and then
     carries on (as Mantle's used to) sees no difference beyond being asked
     again sooner. Safe to interrupt over and over: the abort() in
     js_async_function_resume is only reached by a catchable error.

  2. JS_MantleDropPendingJobs(ctx) (quickjs.h, quickjs.c): frees one context's
     queued jobs without running them; upstream only offers running a job.
     Mantle stops draining the queue once a call is over its CPU limit (a job
     can queue the next one forever), so a stopped script may leave jobs behind.

  3. A queued job holds a reference on its context (JS_EnqueueJob,
     JS_ExecutePendingJob, JS_FreeRuntime). Upstream keeps a bare pointer, which
     dangles when the context goes away first; now that jobs can stay queued
     from one tick to the next, that must not happen. JS_ExecutePendingJob
     hands back a NULL context when the job held the last reference.

0004 (its hunks are inside the 0003 patch file, marked "MANTLE (0004)")

  BigInt multiply, divide, power, parsing and printing, and typed-array sort
  without a comparator, are one bytecode each but can be a second of work, so
  a short loop of them held the thread for minutes. They now charge the
  interrupt counter for their work (js_mantle_charge_interrupts, patch 0002).
  js_bigint_pow also frees its partial result when a step fails. Results are
  the same.

0005-mantle-charge-native-work.patch

  Native loops whose work grows with the product of two sizes a script picks
  could still run for minutes in one call (sorting 100,000 long strings that
  differ in the last character). Goes further than 0002 item 8, which left the
  linear natives to the handler's clock.

  1. __js_poll_interrupts(): every 20 polls it looks at the CPU's cycle counter
     and calls the handler early when it has not run for about a third of a
     millisecond. A loop of linear natives (copies, fills, joins, number
     parsing) is now stopped within some 20 calls instead of 1000. The handler
     still runs at least once per JS_INTERRUPT_COUNTER_INIT polls.

  2. js_mantle_note_work(ctx, units): js_mantle_charge_interrupts() for places
     that cannot throw. It brings the next handler call closer; 64 bytes of
     work count as one poll. Used by js_alloc_string, rope rebalancing, string
     < and ===, hashing a Map key or property name, and walks over keys made
     to share one hash.

  3. Charged or polled inside: Array.prototype.sort / toSorted without a
     comparator, String.raw, replace / replaceAll (and "$<" without a ">"),
     split, padStart / padEnd, repeat, RegExp replace, JSON.parse,
     JSON.stringify, %TypedArray%.prototype.join, and built-in iterators
     driven by native code (JS_IteratorNext2; Set methods, iterator helpers).

  4. libregexp.c: a match polls once per 64 steps of plain pattern, back
     reference or capture-stack search, and reports its polls to the caller
     through the new hook lre_mantle_note_work() (libregexp.h). Compiling a
     pattern never polled; it now charges each term and everything it reads or
     moves again for that term, and js_compile_regexp() turns the text
     "interrupted" into the uncatchable error.

  5. libunicode.c, sort_cc(): more than 64 combining characters in a row are
     sorted by counting instead of by insertion (String.prototype.normalize).
     The result is the same.

  6. Weak references know what points at them, so freeing N weak maps with the
     same key takes N steps instead of N * N / 2. That ran in a finalizer,
     where nothing can be interrupted.

  7. js_evaluate_module(): 0003 makes the poll after a stop stop again. For a
     script stopped at its top level that poll was the call that rejects the
     module's promise, so the rejection tracker never heard of it and the
     creator lost the message and the line. That call now gets a few polls.

  Results are unchanged. Not covered: names made to share one shape hash, the
  garbage collector's own time, and one comparison of two strings built by
  concatenation (up to 2^30 characters without the memory for them).

Re-vendor record, v0.16.2 -> v0.18.0
------------------------------------

  Both patches were replayed against pristine v0.18.0 and regenerated from the
  result (the .patch files here apply cleanly to a pristine v0.18.0 tree and
  reproduce upstream/ byte for byte). Every quickjs.c and libregexp.c hunk
  applied with line offsets only. The one quickjs.h hunk (0002 item 8) no
  longer matched, because upstream's JSInterruptHandler now takes the
  JSContext instead of the JSRuntime (upstream PR 1802); it was re-added by
  hand after the new declaration. Mantle's handlers (MantleQuickJS.cpp,
  MantleQuickJSRuntime.cpp) take the JSContext to match.

  Checked in v0.18.0 and left unpatched, with reasons:
  - String-to-code: JS_EvalObject is still the only funnel (direct eval,
    indirect eval, js_function_constructor). The other runtime compile path,
    JS_DetectModule (quickjs.c, QJS_DISABLE_PARSER guard), builds its own
    throwaway runtime and is not reachable from JS.
  - import(): the new JS_SetDynamicImportFunc / JS_FinishDynamicImport
    (upstream PR 1860) only changes behaviour once an embedder registers
    a dynamic-import function. Mantle does not, so import() still goes
    through js_dynamic_import_job -> JS_LoadModuleInternal -> the module
    loader Mantle installs.
  - Array-like loops: no new Array.prototype or other length-driven loop was
    added. Changed loops (String.prototype.repeat, copy_str16) allocate in
    proportion to their length, so the memory limit bounds them.
  - OOM and every InternalError (JS_ThrowInternalError, new InternalError(),
    "string too long") are now uncatchable by script (upstream PRs 1810,
    1814), like "interrupted" already was.

  On Windows with core.autocrlf=true the checked-out .patch files carry CRLF
  line endings, which git apply rejects ("corrupt patch"); apply the committed
  text instead: git show HEAD:<path to patch> | git apply --directory=... -
