# Fennec Scope and Trust Model

This document is the short statement of what Fennec tries to guarantee, what it
does not guarantee, and what a reviewer must still verify before shipping a
component. It is intentionally conservative: if a property is not listed under
"In scope", treat it as outside the guarantee even when the current compiler
happens to reject the program.

## 1. Product scope

Fennec is a small compiled language and C emitter for safety-critical
components that are linked into an existing C, RTOS, bare-metal, or kernel
project. The intended use is parsers, protocol engines, OTA/config handling,
framing, and other state machines that can be exposed through a C ABI.

Fennec is not:

- a replacement for C or a general-purpose application language;
- a sandbox or an exploitation language;
- a proof-carrying compiler or a formally verified toolchain;
- a package manager, GUI toolkit, database, or network application framework;
- a complete replacement for secure boot, flash drivers, or a hardware root of
  trust.

## 2. In scope

The compiler and runtime are designed to provide the following properties for
safe Fennec code (that is, code outside `unsafe` and without `extern` calls):

- type checking before C emission, including struct/array destructuring
  pattern checks (field existence, struct type, array length, duplicate names
  and duplicate fields) with no reference bindings;
- bounds, null, division-by-zero, shift-count, and signed-overflow checks at
  run time in the generated executable runtime;
- target-aware inline-asm constraint validation for the `cortex-m3` and
  `riscv32` profiles through `fennec check`, `fennec lib`, `fennec build` and
  `fennec cross` (template instructions, memory effects and clobbers remain
  the target toolchain's responsibility);
- lexical borrow checking for `ref<T>` and `refmut<T>`, including local loans,
  disjoint struct-field loans, short-lived reborrows, and non-escaping
  restrictions;
- rejection of `slice` and `string` values that would outlive local storage or
  an enclosing `arena` block;
- rejection of `extern` calls that receive a slice whose backing storage cannot
  outlive the call;
- exhaustive `match` checking: `_`, or all `Ok`/`Err` arms for `Result`, or all
  items for an enum;
- deterministic, readable C output without hidden threads, garbage collection,
  or runtime reflection;
- a repository quality gate (`tools/fennec_tools.py c-quality`) that checks
  deterministic kernel-profile C/header output, `#line` bounds, strict host
  compilation and host ASan/UBSan compilation (not target execution);
- selective minimal runtimes for `--freestanding`, `--kernel`, and library
  builds, so allocation-free components do not pull in libc allocation, stdio,
  file, or formatting helpers;
- explicit `unsafe` blocks for raw pointers, inline assembly, atomics, and
  other operations that cannot be checked by the type system;
- an FFI inventory command (`fennec ffi`) that lists `extern`, exported
  functions, structs, and risk categories, and exits non-zero in `--strict`
  mode when risky declarations are present.

## 3. Out of scope

The following are explicitly not guaranteed:

- Memory safety across `unsafe`, `extern` functions, raw pointers, casts,
  inline assembly, or manually managed C buffers. These are trust boundaries.
  A successful compile does not prove that the C side respects the ABI or the
  lifetime of data passed across it.
- ABI compatibility with a C declaration that the compiler cannot inspect.
  Fennec emits a C header for its own libraries, but `extern` declarations are
  declarations made by the programmer; `fennec ffi` reports them rather than
  proving that the linked C matches them.
- Thread safety, reentrancy, interrupt safety, atomic ordering beyond the
  documented compiler builtins, and stack-usage or worst-case execution-time
  bounds. These depend on the target, interrupts, stacks, and calling code.
- Portability or correctness of architecture-specific wrappers
  (`lib/arch_arm.fncx`, `lib/arch_rv32.fncx`) and external `.S` routines.
  These are intentionally target-specific and are part of the reviewed
  low-level assembly surface.
- Filesystem, network, clock, entropy, and other operating-system services.
  Kernel-profile and freestanding builds intentionally exclude them.
- Secure boot, trusted key storage, key rotation/revocation, anti-rollback
  enforcement, fault-injection hardening, and flash atomicity by themselves.
  `lib/ota.fncx`, `lib/ota_ed25519.fncx` and `lib/ed25519.fncx` provide CRC
  integrity, policy helpers, HMAC/Ed25519 signature verification and OTA
  state-machine structure; a product still needs protected trust anchors,
  secure boot, hardware rollback protection, and a flash driver that guarantees
  erase/program atomicity. The Ed25519 library verifies signatures only and
  provides no signing or key generation.
- Physical NOR flash behavior, brown-out behavior, and power-loss recovery.
  The repository contains deterministic host simulations of byte-level power
  cuts, not hardware validation or qualification.
- Full functional correctness of a protocol implementation. Fuzzers and host
  tests increase confidence for the covered inputs and invariants; they are
  not a proof and do not replace interoperability, conformance, and security
  testing on the target. The same applies to the compiler fuzz/property
  harness in `tests/compiler_fuzz/`.
- The correctness of the host C compiler, linker, startup files, or linker
  scripts. Fennec trusts the selected C toolchain (GCC or Clang) and the
  target package. The QEMU startup/BSP files under `targets/`,
  `examples/cortex_m_app/`, `examples/cortex_m_ota/` and
  `examples/cortex_m_cmake/` (which reuses the `cortex_m_app` BSP) are
  reference integration material, not vendor board ports, pin/clock
  configuration, real UART hardware or production BSPs.
- Target execution, hardware timing, and target sanitizer behavior inferred
  from `c-quality` or hosted ASan/UBSan runs. Those checks compile or run
  generated C on the host and do not replace target testing.
- Dynamic `printf`/`print` format strings. Literal formats are checked at
  compile time; non-literal formats are not validated, so untrusted data must
  be passed as `%s`, never as the format string.
- Self-hosting completeness. The self-hosted lexer and parser are learning
  and bootstrapping steps, not the production compiler.

## 4. Trust boundaries

Review these boundaries before integrating a Fennec component:

1. **Generated C and the C toolchain.** Fennec emits C that relies on GNU C
   extensions in several places. The selected compiler, warning flags, and
   target ABI are part of the trusted computing base.
2. **`unsafe` blocks and assembly.** Raw pointer dereferences, pointer
   arithmetic, casts, inline assembly, atomics, and kernel entry points are
   programmer responsibility. Architecture wrappers and external `.S` files
   are also low-level assembly surfaces; keep them small and audit each one.
3. **`extern "C"` declarations.** Verify function signatures, calling
   convention, integer widths, struct layout, nullability, buffer lengths, and
   ownership assumptions against the linked C. Use `fennec ffi --strict` in
   review and CI to keep the list visible.
4. **Exported library API.** Generated headers expose `F_slice`, result
   typedefs, structs, and `fn_<name>` functions. C callers must pass valid
   slices (`len >= 0`, `data != NULL` when `len > 0`) and must not retain
   borrowed views after the owning storage is released.
5. **Host environment.** OS calls, file paths, environment variables, command
   line arguments, and external libraries are untrusted inputs. Validate them
   in Fennec or in a reviewed C shim before they reach protocol or OTA logic.
6. **Persistent state and firmware.** Treat flash contents, OTA metadata,
   boot selectors, and trial markers as attacker-controlled unless the product
   has authenticated them and its flash driver enforces atomic updates.

## 5. Review checklist

For a component intended for production:

- Compile with warnings enabled by the project and the C compiler, and build
  with the same profile (`--freestanding`, `--kernel`, or normal) used on the
  target.
- Run the repository test suite and any component-specific fuzz or host tests.
  Add deterministic tests for every externally reachable error path.
- Run `fennec ffi <files> --strict` and review every reported `extern`,
  exported function, struct, and risky construct.
- Inspect every `unsafe` block, `extern` call, raw pointer, inline `asm`,
  external `.S` routine, architecture wrapper, and kernel entry point. Use
  wrappers for simple operations and `.S` for larger routines; direct inline
  `asm` is the last resort.
- Check that allocation-free and kernel-profile outputs contain no forbidden
  runtime helpers, libc allocation, stdio, file, or formatting services.
  Run `python tools/fennec_tools.py c-quality` on kernel-profile sources and
  review its strict-warning and sanitizer results as host evidence only.
- Confirm that no untrusted value can become a format string, array length,
  pointer, or unchecked arithmetic operand.
- For OTA: verify signatures independently of CRC (for example with
  `ota_policy_verify` or `ota_policy_verify_ed25519`), protect and authorize the
  configured trust anchors, bind images to hardware, enforce rollback policy in
  persistent storage, and confirm that a power loss at every erase/program step
  leaves a bootable state on the actual device.
- For C integration: compile one translation unit including the generated
  headers, check struct sizes and alignment with static assertions, and test
  every exported symbol from C. Build and run the external
  `examples/cortex_m_app/`, `examples/cortex_m_ota/` and
  `examples/cortex_m_cmake/` projects (or equivalent projects for the real
  target) to verify the generated libraries against an independent BSP,
  startup file and linker script. Apply the matching `--target` check to
  `fennec check`, `fennec lib`, `fennec build` or `fennec cross` whenever
  inline `asm` is present.

## 6. Status

This scope describes the current Core Fennec 1.0 implementation. It is not a
certification, and it does not claim that every possible program has been
tested. When the language or runtime changes, update this file together with
`SAFETY.md`, `README.md`, and the test suites.
