# Fennec Safety and Audit Guide

This document states what the Fennec compiler and generated runtime guarantee,
where the trust boundaries are, and how to audit emitted C. It describes Core
Fennec 1.0 as implemented in this repository.

## 1. Scope and trust model

Fennec compiles a small statically typed language to readable C. It is meant
for C and embedded components where explicit checks, explicit `unsafe` blocks
and auditable output are more useful than a large trusted runtime.

The following are trusted by the safety argument:

- the Fennec compiler and its C output (not formally verified; review it like
  any other compiler);
- the C compiler and toolchain (GCC or Clang; generated code uses GNU
  extensions such as statement expressions, `__typeof__`, overflow builtins,
  attributes and `#line`);
- startup code, linker scripts and support code from the target or host;
- every `extern` declaration and its C implementation;
- code inside `unsafe` blocks, including raw atomics and `asm`;
- target/toolchain support for `section`/`interrupt` attributes and atomic
  instructions or `libatomic`;
- C callers of a generated library and their ABI assumptions;
- standard-library modules that use `extern "C"` allocation (`lib/str.fnc`,
  `lib/map.fnc`, `lib/vec.fnc`, `lib/string.fnc`, `lib/path.fnc`, `lib/io.fnc`)
  and any user-supplied allocator, output sink or panic hook.

If any of these are wrong or hostile, the guarantees in section 2 do not
apply. Fennec is not a sandbox, not a capability system, not a verified
compiler, and not a replacement for process isolation on untrusted code.

## 2. Guarantees in safe Fennec

For Fennec source that uses no `unsafe`, no `extern` declarations, no `asm`
and no modules built on them:

- Types are checked statically. Fixed-width integers, floats, booleans,
  strings, arrays, slices, structs, enums, `Result`, function pointers and
  C-compatible structs are checked before code generation. Pointer casts,
  integer-to-pointer casts and pointer-to-string casts are rejected outside
  `unsafe`.
- Safe references `ref<T>` and `refmut<T>` are checked by a local lexical
  borrow checker: shared/mutable conflicts, writes while borrowed, disjoint
  struct-field loans, temporary borrows and non-escaping restrictions are
  enforced before code generation. Safe references cannot be stored in
  aggregates or globals or returned from functions. This is not a full
  ownership/move/drop system, and raw pointers and values obtained from
  `extern`/`unsafe` are not lifetime-tracked.
- The compiler rejects returning or assigning a slice whose elements live in a
  local array, returning or assigning a string allocated inside a finished or
  enclosing `arena` block, and passing a locally backed slice to an `extern`
  function. Provenance follows ordinary `let`, destructuring patterns,
  `if let`, `while let`, `match` bindings and `for` loop variables; safe
  parameter slices may be returned and are tracked as caller-owned. Provenance
  is retained only for value types that can carry slices or strings, so scalar
  fields and elements extracted from aggregates that also hold slices do not
  inherit unrelated slice provenance.
- Struct and array destructuring is checked statically: fields exist and belong
  to the matched struct, array pattern length matches the array type, duplicate
  binding names and duplicate fields are rejected, reference bindings are
  rejected, and every bound value is converted or copied according to its
  checked field/element type. `_` creates no binding.
- `match` must be exhaustive: a `_` arm, both `Ok`/`Err` arms for `Result`, or
  every item for an enum. Guarded arms do not count as otherwise exhaustive.
- Array, slice and string indexing and slicing are checked against the
  runtime length (`[0, len)`). Slices carry pointer plus length.
- Runtime helpers validate slice bounds and pointer overflow, reject negative
  or oversized file byte counts, reject malformed output slices, treat a null
  string as length zero for `len` and as a checked panic for `ord`, and use
  unsigned shifts for `shl`. `for` range bounds are evaluated once and checked
  to fit `int32` before the loop starts.
- Integer division and `%` by zero, `MIN / -1` and `MIN % -1` are checked.
- Signed integer overflow in `+`, `-`, `*` and unary `-` is checked using the
  compiler's overflow builtins. Unsigned arithmetic wraps as in C.
- Shift counts that are negative or at least the operand width are checked.
- Null pointer dereferences and null string indexing that reach generated
  runtime helpers are checked. Safe access to a struct field through `ptr<T>`
  is null-checked.
- Compiler-managed strings and temporary values use an arena. An `arena`
  block releases every allocation made inside it when the block exits,
  including on early `return`; unblocked arena allocations are released at
  exit in hosted executables. There is no manual free for arena strings, so
  the compiler's own string helpers do not create double frees. Safe returns
  and assignments that would carry an arena string or locally backed slice out
  of its lifetime are compile errors. Raw pointers obtained through `unsafe`
  are not tracked; retaining one past its arena block or local object is still
  a use-after-free.
- Failures are explicit: `Result` values carry `Ok`/`Err`, and failed runtime
  checks call a panic path instead of continuing with an invalid value.
- A program that does not use a runtime feature does not get that helper in
  minimal/freestanding/kernel/library output. Output is plain C with `#line`
  mapping back to source, with no hidden threads, timers or background work.

The guarantees do not cover GCC/Clang atomic semantics, inline asm correctness
or linker placement: those are target/toolchain contracts. Atomics and `asm`
require `unsafe` precisely because the compiler cannot validate their pointer
arguments, memory ordering assumptions, constraints or operand clobbers.

These guarantees are about memory and arithmetic safety in the Fennec subset.
They are not a proof of functional correctness, termination, timing behaviour,
or absence of compiler bugs.

## 3. Runtime checks and failure behaviour

A failed check enters the generated panic path:

- In a normal hosted executable the full runtime prints
  `fennec: <message> at line <N>` to stderr and exits with status 1, or calls
  the installed panic hook first and then exits with status 1.
- In minimal freestanding or library output, the panic path calls the hook if
  one is installed (`fennec_set_panic_hook`) and then halts in an infinite
  loop. Without a hook it halts silently, because stdio is not linked. A panic
  hook must not return if the caller needs orderly termination.
- In a `--kernel` library, runtime checks call the weak
  `fennec_kernel_panic(const char *msg, int32_t line)` hook declared in the
  public header. The default implementation halts in a loop; a target host may
  override it with a strong definition. There is no hook setter, no runtime
  lifecycle wrapper and no libc output in kernel output.
- Panics are fail-stop. Deferred statements (`defer`) do not run when a
  runtime check fails. In a hosted executable, `exit(1)` runs C `atexit`
  handlers, including the full runtime's arena release; in the freestanding,
  library and kernel halt paths no cleanup runs, so the target must be reset
  externally. `arena` block cleanup runs on normal scope exit and early
  `return`, not after a panic.

The following are deliberately not checked by the compiler and follow C or
platform behaviour:

- raw pointer arithmetic, pointer validity, alignment and aliasing;
- raw slices, raw pointers, function pointers and references obtained through
  `unsafe` or `extern` that outlive their backing storage;
- numeric casts (they truncate, wrap or change signedness as in C);
- out-of-range or NaN float-to-integer conversions, and floating-point
  arithmetic, division by zero, infinities and NaNs (C semantics);
- validity of a function pointer or callback obtained through `extern` or
  `unsafe`;
- memory allocation sizes overflowing an allocator's own arithmetic;
- dynamic `printf` format strings. Literal formats are checked at compile
  time, but a non-literal format passed to `printf` is not validated. Never
  pass an untrusted string as a format; use `"%s"` and pass the string as an
  argument. Hosted executables use the C library `printf`; minimal builds use
  the small generated formatter.

## 4. `unsafe` blocks

`unsafe |> ... <|` is the audit boundary for raw operations. It is required
for dereferencing a raw pointer, indexing a `ptr<T>`, raw pointer arithmetic,
assigning through a pointer, casts involving pointers, `as string` from a
pointer, `asm(...)` and all `atomic_*` operations. Outside `unsafe`, `&place`
and `&mut place` create checked `ref<T>`/`refmut<T>` references. Inside
`unsafe`, `&place` produces a raw `ptr<T>` (the legacy C-compatible form) while
`&mut place` still produces a checked `refmut<T>`; reference access rules are
not disabled by `unsafe`. `null` produces the null pointer and is only
meaningful with a pointer type.

Atomic operations (`atomic_load`, `atomic_store`, `atomic_xchg`,
`atomic_add`, `atomic_sub`, `atomic_or`, `atomic_and`, `atomic_xor`,
`atomic_cas`, `atomic_fence`) emit GCC/Clang `__atomic_*` builtins with
`__ATOMIC_SEQ_CST`. `atomic_cas` returns the observed value (old value on
success, current value on failure). The compiler checks pointer and operand
types but does not verify alignment, object lifetime, ABI compatibility with
the target atomic implementation, or that a lock-free algorithm is correct.
On targets without native atomics the toolchain may emit calls into
`libatomic`; kernel and bare-metal builds must provide or avoid those symbols.

`asm` accepts one of these forms:

- `asm(template)` - volatile GNU asm, no operands;
- `asm(template, clobbers)` - volatile asm with comma-separated clobbers;
- `asm(template, constraint1, operand1, constraint2, operand2, ... [, clobbers])`
  - ordered operand pairs. Constraints beginning with `=` or `+` are outputs;
  others are inputs. Outputs must precede inputs, at least one output is
  required, and at most two outputs and four inputs may be supplied. Output
  operands are non-void raw pointers of one shared element type `T`; input
  values must have type `T`. With an even total argument count the last
  argument is a clobber list. Operands are numbered outputs first, then inputs;
  read-write `+` outputs load their initial value and all outputs are stored
  back, with the expression yielding the first output.

The template, constraints and clobber list must be string literals. Fennec
checks the operand shape; rejects empty constraints, whitespace/control
characters and empty comma alternatives; requires a constraint character after
optional modifiers (`& % ? ! # *`); requires clobber names to be non-empty
comma-separated ASCII identifiers; rejects bare trailing `%`; and checks that
numeric `%N` template references are smaller than the operand count (`%%` is a
literal percent). C escape sequences in the template are decoded before the
numeric `%N` scan and decoded NUL bytes are rejected; constraints and clobber
lists must not contain backslash escapes. When a target is known through
`fennec check --target <name>`, `fennec lib --target <name>`, `fennec build
--target <name>` (or a `target` key in `fennec.toml`) or `fennec cross --target
<name>`, constraint
letters are limited to a documented subset: generic `r m o g X i n s p` and
matching operand digits; `cortex-m3` adds `l h b k I J K L M G j`; `riscv32`
adds `I J K L A R S Q`. Without a target only the structural checks apply. The
compiler does not validate constraint modifiers, template instruction syntax,
memory effects, clobber register names or clobber sufficiency, and it does not
add missing clobbers. Review every `asm` call against the target compiler
manual (for example the GCC extended-asm operand and clobber rules).

`unsafe` does not disable the normal checks on Fennec operations; it permits
the raw operations above. Once a raw pointer is used, the programmer is
responsible for:

- proving the pointer is non-null and points to a live, correctly aligned
  object of the right type;
- keeping lengths in bounds before slicing or indexing raw memory;
- keeping the backing storage alive for the whole raw access;
- respecting aliasing, volatile and packed-layout rules;
- keeping assembly constraints and clobbers correct.

Generated C does not add a comment marker around an `unsafe` block; it lowers
to a plain C block. Audit `unsafe` in the Fennec source, and use the `#line`
directives in the generated C to map suspicious C to its source statement.
Keep `unsafe` blocks small, wrap them in safe functions, and document each
precondition.

## 5. `extern "C"` and the C library boundary

Calls to `extern` functions are allowed from otherwise safe Fennec; declaring
an `extern` function is itself the trust boundary. The compiler checks the
Fennec-side types and emits a prototype, but it cannot check the C
implementation. A mismatched prototype, ABI, calling convention or variadic
argument list is undefined behaviour.

`extern` code can write through pointers, return invalid strings, invalidate
slices or call back with unexpected values. Null checks on pointer results
still work, but they cannot validate arbitrary C memory. Treat every `extern`
declaration as reviewed third-party code.

Safe calls refuse to pass a slice backed by a local array or a parameter slice
to an `extern` function, because C could retain its pointer after the call.
Strings allocated in an `arena` block are likewise rejected as `extern`
arguments. Use an owned buffer/arena lifetime that outlives the call, or keep
the C interaction in a reviewed `unsafe` wrapper. Run
`fennec ffi <files> --strict` during review and CI to list `extern`, exported
functions, structs and risky declarations; the report is an inventory, not an
ABI proof.

At the generated library boundary (`fennec lib`):

- the public header exposes `F_slice` as pointer plus length, `Result` structs
  and `F_<Struct>` layouts; the C caller must use the same header, compiler,
  architecture and ABI flags;
- the C caller must pass a `data` pointer that is valid for `len` bytes (or a
  null pointer only with `len == 0`) and must keep buffers alive for the call;
  Fennec bounds checks validate against `len`, not against the caller's real
  allocation size;
- strings passed from C must be valid NUL-terminated strings for the call, and
  returned pointers/slices must be used within their lifetime;
- `F_` structs, `enum` constants, function-pointer typedefs and `Result`
  layouts are ABI contracts, not validated at run time;
- generated headers guard the shared `F_slice` and `Result` typedefs
  (`FENNEC_COMMON_F_SLICE` and `FENNEC_TYPEDEF_<name>`) so a C source can
  include headers from multiple Fennec libraries in any order. Component
  structs and enum constants remain in one shared `F_`/global namespace, so
  duplicate names with different layouts are still a C compile error or ABI
  hazard;
- the generated header declares `fennec_runtime_init()`,
  `fennec_runtime_cleanup()` and `fennec_set_panic_hook()` for normal library
  builds. A host using allocation helpers should call `fennec_runtime_init()`
  once and `fennec_runtime_cleanup()` at shutdown; otherwise arena allocations
  live until the process exits. A `--kernel` library instead declares only the
  intended `fn_*` functions and the weak `fennec_kernel_panic` hook; it has no
  runtime lifecycle or hook setter.
- `section` and `interrupt` attributes are emitted to the C toolchain; the
  generated header declares normal `fn_*` prototypes. The host/linker is
  responsible for matching the target ABI, vector table and interrupt calling
  convention. `interrupt` expands to `__attribute__((interrupt))` on ARM and
  RISC-V and to nothing on hosted x86.

Standard-library modules built on `extern "C"` have their own lifecycle:
`lib/str.fnc` `Buffer`, `lib/string.fnc` `String`, `lib/vec.fnc` `I64Vec` and
`lib/map.fnc` `Map` use `malloc`/`realloc`/`free` or store keys by reference,
so their memory must be freed manually and not used after free; map keys must
outlive the map. `lib/path.fnc` and `lib/io.fnc` build on those modules and
the file helpers. These modules are part of the trusted code base when used,
and they are not suitable for the kernel profile. `lib/ring.fnc` is a
fixed-capacity allocation-free ring buffer and can be used in freestanding or
kernel code.

### 5.1 Low-level Assembly and Architecture-Specific Code

Choose the narrowest tool for the job:

| Task | Approach |
| --- | --- |
| Simple operation (`nop`, `wfi`, interrupt enable/disable, fence) | Link the matching `lib/arch_arm.fncx` or `lib/arch_rv32.fncx` wrapper |
| Larger routine (context switch, startup, low-level ISR) | External `.S` file called through `extern "C"` |
| Small custom sequence | Direct `asm` inside `unsafe` as a last resort |

Architecture wrappers are target-specific, not portable: `lib/arch_arm.fncx`
contains Thumb-2 instructions and `lib/arch_rv32.fncx` contains RV32I
instructions. Importing the wrong module fails at assembly time rather than
being silently adapted. There is no compiler `cfg` or automatic target
selection. `tests/arch_arm/` and `tests/arch_rv32/` execute `nop` and
interrupt/fence wrappers under QEMU; `wfi` wrappers are compiled and linked
only because executing `wfi` without an interrupt or timer wake source hangs.

For external `.S` routines, declare the symbol with `extern "C"` and link the
assembly object with the generated C, target startup/support files and linker
script. Fennec does not add an extra-sources flag; `fennec --freestanding
app.fnc build/app.c` emits C and the target toolchain performs the link.
`tests/asm_external/` exercises this path on Cortex-M3 and RV32 in QEMU.

Strict rules for inline assembly remain:

- `asm` is rejected outside `unsafe`;
- operands are raw pointers `ptr<T>` or values of the matching type; `ref<T>`,
  `refmut<T>`, slices and borrowed references are not accepted as operands;
- clobbers are never inferred; the programmer must list `"memory"`, `"cc"`,
  register clobbers and any other target-specific effects;
- an `asm` `"memory"` clobber prevents compiler reordering only; it does not
  emit a hardware memory barrier. `atomic_fence()` emits
  `__atomic_thread_fence(__ATOMIC_SEQ_CST)`, whose hardware lowering depends on
  the target and compiler;
- target constraint letters are only checked against the bounded
  `cortex-m3`/`riscv32` profiles when a target is selected; template
  instruction syntax, modifiers, memory effects, clobber correctness, ABI and
  interrupt context remain the programmer's responsibility and must be
  reviewed against the target compiler manual even when Fennec accepts the
  operand shape.

## 6. Minimal, freestanding and library output

Minimal runtime selection applies to `--freestanding` builds and all
`fennec lib` builds. Only the includes, type definitions and helpers actually
referenced by the component are emitted. Allocation-free components such as
`lib/modbus.fncx`, `lib/ota.fncx`, `lib/framing.fncx`,
`lib/modbus_stream.fncx` and `lib/isotp.fncx` include only `<stdint.h>`,
`<stdbool.h>` and `<stddef.h>`, contain no entry point, and use no libc
allocation, stdio, file or formatting helpers. `tests/minimal/` builds those
components with `--freestanding`, rejects forbidden tokens in the generated C,
compiles it with `-ffreestanding -Wall -Wextra`, and runs C hosts against the
archives.

In freestanding output the runtime is deliberately self-contained:

- file helpers are stubs: reads return empty results and writes/exists/append
  return `false`; they do not call the host OS;
- `rand()` is a deterministic local LCG seeded with 1;
- `arg_count()` is 0 and `arg(i)` returns an empty string; freestanding entry
  passes no process arguments;
- allocation needs an allocator supplied with `set_allocator`; without one a
  runtime check panics with `no allocator`. Allocating freestanding builds
  therefore have no hidden libc fallback;
- output goes through the callback installed with `set_output` using the small
  generated formatter; if no sink is installed, output is discarded.

Non-freestanding library builds may use libc fallbacks for features the
component actually references (for example `malloc` for allocation helpers or
stdio for file helpers), but never pull in a feature that is unused.
Non-freestanding executable programs use the full runtime with libc stdio,
files, `malloc` and `printf`; in that mode `set_output` is a no-op and output
goes to stdout.

### 6.1 Kernel profile (`--kernel`)

`fennec lib component.fncx -o libfoo.a --kernel` implies `--freestanding` and
adds a library-only, no-services policy checked in semantic analysis and
codegen:

- `main` is rejected and no entry point (`main`, `_start`, `__fennec_entry`,
  `__fennec_user_main`) is emitted;
- `print`, `printf`, `arg`/`arg_count`, `rand`, `set_allocator`,
  `set_panic_hook`, `set_output`, file helpers, allocating string/hex/base64
  helpers, `string +` and math/libm helpers are rejected;
- generated C includes only `<stdint.h>`, `<stdbool.h>`, `<stddef.h>` and
  explicitly imported C headers; no libc allocation, stdio, formatting, file
  or string runtime is emitted;
- runtime checks call the weak `fennec_kernel_panic` hook; the default body
  loops forever. A strong definition in the host or target support replaces
  it. The header does not declare `fennec_runtime_init`,
  `fennec_runtime_cleanup` or `fennec_set_panic_hook`.

Atomics, `asm`, `volatile`, `arena` scopes, `section`/`interrupt` attributes
and allocation-free standard modules such as `lib/ring.fnc` remain available.
The kernel profile does not prove that every emitted atomic or `asm` operation
is legal on the target; verify the generated C and link map. `tests/kernel/`
checks Modbus, OTA, framing, Modbus stream, ISO-TP and atomics kernel libraries
with C hosts and forbidden-token checks; `tests/kernel_negative/` checks the
rejection list. `tests/industrial_bridge/` exercises a kernel-profile gateway
that combines framing, Modbus and stream parsing behind the C ABI.
`tests/modbus_gateway/` exercises the single-slave RS-485 RTU/TCP gateway case:
the host must validate configuration, respect `gw_busy` when buffering new TCP
requests, supply real serial timeouts, and implement RS-485 direction control;
the component itself enforces the configured unit/register window, request
lengths, response echo/byte-count checks, CRC validation and bounded retries
before emitting TCP responses. It refuses new TCP input while a response is
pending (`ResponsePending`), and `gw_reset` clears stream, transaction, retries
and pending output. The gateway caches the last completed request by TCP
transaction id, unit, function and exact request bytes and replays its response
on an immediate retransmission; this prevents lost responses from duplicating
writes, but only one completed transaction is retained, a different PDU with
the same transaction id is treated as a new request, and `gw_reset` clears the
cache. The host must enforce a timeout for partial MBAP frames using
`gw_stream_pending` and reset stale input. `tests/modbus_gateway/fuzz.c` drives
100,000 deterministic randomized operations across valid transactions, local
exceptions, timeout sequences, corrupted responses, arbitrary byte streams,
partial frames, duplicate replay and invalid configs; Linux CI also runs this
harness under ASan/UBSan. Its fixed-size state is reentrant only when a
separate `Gateway` value is owned by one execution context at a time.
`tests/modbus_gateway_interop/host.c` drives the generated gateway over TCP
with the real `libmodbus` client across read/write and exception paths. This
checks C ABI and wire interoperability only; `libmodbus` is a test-only
dependency, not part of the generated component, and interoperability with one
client library does not prove conformance to every Modbus device.

`lib/modbus_ascii.fncx` is an allocation-free ASCII Modbus framing component:
it validates `:` start and CR/LF end delimiters, even hex length, hex digits,
minimum frame length and LRC before writing decoded bytes to the caller's
output slice, returning explicit errors (`BadStart`, `BadEnd`, `OddLength`,
`BadHex`, `BadLrc`, `BadLength`, `TooShort`, `NoSpace`). `tests/modbus_ascii/host.c`
checks valid and malformed frames and `tests/modbus_ascii/fuzz.c` drives 100,000
deterministic encode/decode/error cases, malformed frames and random input;
Linux CI also runs that fuzz harness under ASan/UBSan. `lib/crc.fncx` provides
allocation-free CRC-8/SMBUS, CRC-16/CCITT-FALSE and CRC-32/ISO-HDLC helpers,
checked against standard vectors and split updates in `tests/crc/host.c`.

`tests/runtime_safety/host.c` checks the runtime boundary for slices supplied
by C through the ABI: negative lengths, null data with non-zero length, negative
or reversed ranges, out-of-bounds indexing and out-of-bounds writes must be
rejected before any access. The host installs a `fennec_set_panic_hook` with
`setjmp`/`longjmp` to observe the expected fail-stop panics; this verifies the
inserted runtime checks only and does not make arbitrary C consumers memory
safe. Linux CI also compiles and runs this host with ASan/UBSan.

`tests/ota_updater/` exercises the streaming FOTA upload state machine in
`examples/ota_updater/updater.fncx`. The component accepts one byte at a time,
starts in `Header` phase, validates the 16-byte FOTA header, enforces the
configured `max_payload` limit before any payload byte is accepted, updates
CRC-32 incrementally, enters `Ready` only after the declared payload length and
CRC match, and enters `Failed` on `BadMagic`, `BadVersion`, `TooLarge` or
`BadCrc`. `upd_feed` returns `BadState` after `Ready` or `Failed` until
`upd_reset`; the host stores payload bytes itself and must only commit them
after `Ready`.

`lib/framing.fncx` supplies the streaming COBS/SLIP decoder used in front of
the updater. It reports `Ok(0)` for no output, `Ok(1)` with one decoded byte,
`Ok(2)` at a frame end, and `BadFraming`/`TooLarge` on malformed or oversized
frames; oversized or malformed input is discarded until the next delimiter.
The host must still enforce its own inter-byte/frame deadlines and buffer
limits.

`ota_policy_check` validates the TLV policy fields: hardware id, image version,
rollback floor and non-empty firmware bytes, plus required/forbidden header
flags. It rejects duplicates, malformed widths, missing fields, wrong
hardware, non-increasing versions and rollback-floor violations. The `OtaAB`
state machine models two slots and trial boot: `begin` invalidates the target
slot before the host writes it and exports safe metadata in place of partial
staging; `stage_ready` requires a newer version and a floor not below the
current floor and not above the version; `commit` switches active slot and
enters trial without moving the rollback floor; `confirm` applies the staged
floor; trial rollback invalidates the rejected image and returns to the old
slot; idle rollback requires a valid target at or above the rollback floor.
Exported records are 52 bytes with `OAB1` magic and CRC-32; import accepts only
stable or trial records. The host must persist the post-`begin` safe metadata
before erasing the inactive slot and the trial record before switching boot
slots, and must implement the actual flash writes and boot selection. CRC-32 is
an integrity check, not authentication: the host must separately verify a
cryptographic signature and secure-boot/anti-rollback policy. The updater and
A/B components do not write flash, verify signatures or provide
confidentiality.

`ota_policy_verify` adds optional HMAC-SHA256 authentication with a key id and
32-byte tag in signature TLV kind `5` (36-byte value), excluding that TLV from
the authenticated payload bytes. `lib/ota_ed25519.fncx` adds
`ota_policy_verify_ed25519` with `OtaEd25519Auth { key_id, public_key,
required }`; signature TLV kind `5` is then a 68-byte little-endian key id plus
64-byte Ed25519 signature, again excluding that TLV from the signed message.
Both reject duplicate signature TLVs, mismatched key ids and bad lengths/tags;
a missing signature is accepted only when `required` is zero, and policy
validation runs before signature verification. `lib/ed25519.fncx` verifies
RFC 8032 signatures using allocation-free SHA-512 and rejects non-canonical
`R`, `S >= L` and non-canonical compressed public keys. These are verification
primitives only: no signing or key generation is provided, and the libraries
do not protect trusted public keys, key storage, rotation/revocation, secure
boot, fault injection or hardware anti-rollback. The host must supply and
protect trust anchors, bind key ids to authorized keys and still enforce its
boot policy. `tests/ota_auth/`, `tests/ed25519/` and `tests/ota_ed25519/`
exercise these paths, including vector, tampering, malformed and non-canonical
cases.

`ota_boot_decide` centralizes boot selection as a pure decision helper over
`OtaAB`: it returns stable, stable-repair, trial, rollback, rollback-bad-image
or failed with a persist flag and the resulting boot slot/state/version/floor/
valid-mask metadata. It requires a persisted trial marker before launching a
trial, rolls back and invalidates a failed trial slot, and only falls back from
a corrupted active slot to an other slot whose version is at least the
rollback floor. The helper updates only in-memory `OtaAB` state; the host must
persist returned metadata when requested and still verify signatures.

`tests/ota_installer/host.c` is an executable host simulation of the complete
update path: dual-bank RAM flash, a 52-byte persistent metadata record, a boot
selector and a host-side `trial_started` marker. It snapshots flash to simulate
power loss after `begin`, during a partial erase/program, after `commit` but
before the trial record is persisted, after the trial record is persisted but
before boot selection changes, with a corrupted trial image, and after failed
trial boots. The simulation persists safe metadata before touching the target
bank and persists the trial record before switching boot, delegates boot
selection to `ota_boot_decide`, rolls back to the last valid slot on failed or
corrupted trial boots, and confirms a successful trial only after persisting
the stable record and raised rollback floor. It checks that idle rollback below
the floor is blocked. `tests/ota_installer/powerloss.c` adds a two-slot NOR
journal simulation with 64-byte metadata slots, 60-byte record programming,
sequence and CRC bytes, `FWI1` bank headers and a two-byte trial marker. It
cuts every programmed byte at begin (61 points), bank programming (109), trial
record (61), rollback record (61) and confirm record (61), plus partial trial
markers, corrupted trial images and corrupted active-slot fallback, for 498
checks. These hosts are reference simulations for ordering and state
transitions, not production bootloaders: a real device still needs flash
drivers with write verification, atomic/fail-safe metadata writes, brown-out
behavior measured on hardware, watchdog supervision, secure boot/signature
validation and a trusted rollback policy outside the updater. Linux CI runs
both hosts under ASan/UBSan.

`examples/cortex_m_ota/` ties these pieces together as an external Cortex-M3
QEMU project built from one generated kernel library. `secure_ota.fncx` imports
`lib.isotp`, `lib.ota_ed25519` and `examples/ota_updater/updater.fncx`;
`secure_ota_verify` runs Ed25519 policy verification with required signatures,
`secure_ota_link_send` drives a classic-CAN or CAN FD ISO-TP transfer with
receiver flow control, and `secure_ota_collect` decodes COBS/SLIP framing
through `FramingStream` into the streaming updater while staging only the
accepted payload. Collection succeeds only after a properly terminated frame
and complete payload, and rejects extra bytes after that frame or a missing
final delimiter. The project's C host provides its own BSP/startup/linker, a
two-bank NOR flash model and fixed test signature fixtures, then exercises
signed classic-CAN and CAN FD transfers, tampered/wrong-key/unsigned and
malformed policy header/key rejection, framing truncation and trailing-data
rejection, OtaAB/OtaBoot byte-level power-loss cuts, trial rollback,
rollback-floor enforcement and fail-closed behavior on a corrupted confirmed
image (437 checks under QEMU). It is an integration reference only: the fixture
keys are test data, the flash model is RAM, and neither the component nor the
host implements secure boot, protected trust anchors, key rotation, a real
flash driver or hardware brown-out qualification.

`lib/isotp.fncx` implements ISO 15765-2 transmit, flow-control and receive
state machines for classic 8-byte CAN and CAN FD frames. `isotp_tx_new` accepts
classic lengths 1..4095 with 8-byte frames; `isotp_tx_new_fd` accepts DLC
lengths `8,12,16,20,24,32,48,64` and `u32` total lengths. TX emits SF for
1..7 bytes, FD-escape SF (`0x00` plus length) for 8..62-byte single frames that
fit in the frame, FF with 12-bit length up to 4095 or the 32-bit FF form for
larger payloads, and CFs with sequence numbers wrapping 0..15; padding is
explicit. `isotp_tx_flow` accepts only well-formed 8-byte FC frames while
waiting, handles CTS block sizes and WAIT, and moves to a failed state on OVFLW
or malformed flow control; `isotp_stmin_us` decodes 0..127 ms, 100..900 us and
reserved values as 127000 us. `isotp_tx_next` rejects calls while waiting and
requires the host to pass the full payload. `isotp_rx_feed` validates classic
and CAN FD DLC lengths, frame type and length, escaped SF, 12-bit/32-bit FF,
SF/CF context, sequence numbers and output capacity; every CF requires the
output slice to remain at least the announced length or returns `NoSpace` and
poisons the receive state. SF/FF errors before a transfer starts leave the
receiver idle, while framing or sequence errors during a transfer require
`isotp_rx_reset`. The component does not validate CAN identifiers, filtering,
bus arbitration, transmit pacing against STmin, inter-byte deadlines or
transport concurrency, and does not implement ISO-TP extended addressing;
those remain host and target responsibilities. `tests/isotp/fuzz.c` runs
20,000 transmit/receive round-trips with WAIT and block boundaries, 20,000
randomized FC frames and 100,000 receive sequences against an independent C
reference model; `tests/isotp/fuzz_fd.c` adds 3,000 CAN FD round-trips and
100,000 mixed classic/FD receive sequences against the reference. On the
receiver side, `IsotpFcTx` (`isotp_fc_tx_new`, `_on_ff`, `_on_cf`, `_take`,
`_wait`, `_overflow`, `_pending`, `_block_remaining`, `_sent`, `_stmin_us`,
`_reset`) tracks block boundaries and emits CTS/WAIT/OVFLW frames. A short
output returns `NoSpace` without clearing the pending CTS; `_overflow` builds
OVFLW and clears pending state. The helper does not schedule frames, drive the
bus, enforce STmin delays or add concurrency protection, so the host must pace
transmissions and own each state value in one execution context.
`tests/ota_isotp/host.c` combines the generated `isotp.h` and `updater.h`
headers and implementations in one C host, drives classic-CAN/COBS and CAN
FD/SLIP links through `IsotpTx`, `IsotpRx`, `IsotpFcTx`, `FramingStream`,
`OtaUpdate`, `ota_policy_check` and `OtaAB`, and compares the output against
`tests/ota_isotp/host.expected`. Linux CI runs both ISO-TP fuzzers, the ISO-TP
host and the OTA-over-ISO-TP host under ASan/UBSan.

`tests/ota_updater/fuzz.c` runs 100,000 deterministic OTA frames, split and
truncated feeds, corrupted headers, overlarge payloads and bad CRCs, then
100,000 streaming COBS/SLIP cases, 100,000 TLV policy cases and 20,000 A/B
state-machine runs against independent C references; Linux CI also runs the
harness under ASan/UBSan. Fixed-size state is reentrant only when a separate
`OtaUpdate`, `FramingStream` or `OtaAB` value is owned by one execution context
at a time.

Checking the libc claim means checking the generated C and the link map, not
just the Fennec source. `extern` declarations, imported C headers and linked
host libraries can always add dependencies.

## 7. Concurrency and reentrancy

The generated runtime is single-threaded. The arena list, allocator hooks,
panic hook, output callback, argument table and file helpers are process-global
mutable state with no locks. Calling generated functions concurrently from
multiple threads, from signal handlers, or reentrantly from a hook is a data
race unless the host adds its own synchronization and follows the hook
contracts. `set_panic_hook`, `set_allocator` and `set_output` are trusted
callbacks; they must not allocate through the same Fennec runtime while the
runtime is already inside a failing check.

The `atomic_*` builtins provide sequentially consistent operations on the
addressed scalar/pointer, but they do not make the rest of the runtime or
surrounding ordinary fields thread-safe. If an interrupt handler and main code
share data, declare shared fields `volatile` where the target requires it and
use atomics or target-specific masking for synchronization. `interrupt` only
requests the compiler attribute; it does not save/restore application state,
mask interrupts, choose a stack, or validate vector-table wiring. `section`
placement and interaction with linker scripts is likewise a host/linker
contract.

## 8. Audit procedure

1. Review Fennec source for `unsafe`, `extern`, `asm`, `atomic_*`,
   `packed`/`volatile` types, `arena` blocks, `section`/`interrupt` attributes
   and imports of modules that use them (`lib/str.fnc`, `lib/map.fnc`, ...).
   Run `fennec ffi <files> --strict` and `python tools/fennec_tools.py lint`
   as machine-assisted checks, not as a replacement for review.
   Review safe `ref<T>`/`refmut<T>` usage with the same care around scopes and
   backing storage, even though the local borrow checker rejects conflicts and
   escaping references. Document every boundary and its preconditions.
2. Review all dynamic `printf`/`print` format strings. Prefer literals; never
   use untrusted input as a format.
3. Generate the C and header with `fennec lib component.fnc -o build/lib.a`
   (add `--freestanding` for bare-metal use or `--kernel` for the no-services
   kernel profile) and keep the generated `.c` as an audit artifact. Compile
   it with warnings enabled, for example:
   `gcc -std=c11 -O2 -Wall -Wextra -ffreestanding -c build/lib.c -o build/lib.o`.
   Use `fennec check file.fnc` for a fast parse/type-check pass before codegen.
   For kernel-profile libraries, `python tools/fennec_tools.py c-quality
   component.fnc` generates the library twice, compares the C/header bytes,
   checks `#line` bounds, compiles the generated C and a header probe with
   strict warnings, and compiles with ASan/UBSan unless `--no-sanitize` is
   passed. This is a host-side quality gate, not target execution or proof.
4. Inspect the generated source. For an allocation-free freestanding or kernel
   component, check that it has `#include` lines only for `<stdint.h>`,
   `<stdbool.h>` and `<stddef.h>` (plus intentional imported headers), and
   contains none of `__fennec_alloc`, `__fennec_printf`, `__fennec_b64`,
   `malloc(`, `fopen(`, `__fennec_entry`, `__fennec_user_main` or (for kernel
   output) `fennec_runtime_init`/`fennec_runtime_cleanup`. If a component uses
   a feature, account for its helper and include explicitly.
5. Inspect the public header and export symbols (`nm`/`objdump`) for the
   intended `fn_*` functions plus the runtime hooks; check that no `main`,
   `_start` or `__fennec_entry` is exported by a library. For `--kernel`, also
   check that only the weak `fennec_kernel_panic` hook is exported and that no
   hook setter or runtime lifecycle symbol is declared. Review `atomic_*` and
   `asm` call sites against the target's compiler manual, ABI and required
   `libatomic`/support routines; review `section`/`interrupt` placement against
   the linker script and vector table.
6. Build the C host or bare-metal image with the same ABI and flags, and run
   sanitizers where the target supports them (ASan/UBSan on hosted builds).
  Run the deterministic fuzz/tests (`tests/modbus`, `tests/ota`,
  `tests/framing`, `tests/modbus_stream`, `tests/isotp`,
  `tests/industrial_bridge`, `tests/modbus_gateway`,
  `tests/modbus_gateway_interop`, `tests/ota_updater`,
  `tests/ota_installer`, `tests/ota_auth`, `tests/ed25519`,
  `tests/ota_ed25519`, `tests/modbus_ascii`, `tests/crc`,
  `tests/runtime_safety`, `tests/arch_arm`, `tests/arch_rv32`,
  `tests/asm_external`, `tests/minimal`, `tests/kernel`,
  `tests/kernel_negative`, `tests/bytes`, `tests/compiler_fuzz`) and add tests
  for every new parser or boundary.
  Build and run the external `examples/cortex_m_app/` and
  `examples/cortex_m_ota/` Makefile projects as reference integrations, and
  the `examples/cortex_m_cmake/` CMake project: all supply their own startup,
  linker and BSP and run generated kernel libraries under QEMU; `cortex_m_app`
  includes two generated headers in one translation unit, `cortex_m_ota`
  exercises signed OTA over ISO-TP and boot rollback, and `cortex_m_cmake`
  drives Modbus/OTA UART traffic against a simulated peer. For `.S` files, also
  review the assembly source and target ABI by hand.
7. For bare-metal builds, verify `-nostdlib` and the link map: unresolved
   symbols should be only intended `extern` functions, target support and
   compiler runtime (`libgcc`). Check stack usage, interrupt safety and that
   the panic halt path is acceptable for the product.
8. Re-run `fennec test` (`tests/run.ps1` and `tests/negative.ps1`) after
   changing the compiler, runtime, a component or a C boundary.

## 9. Known limitations summary

- Local borrow checker only: `ref<T>`/`refmut<T>` are lexically checked and
  non-escaping, but there is no full ownership, move or drop system. Slices,
  raw pointers and function pointers can still outlive storage, including
  storage released when an `arena` block exits or obtained through
  `unsafe`/`extern`, and references cannot cross C ABI boundaries.
- Manual standard-library resources (`Buffer`, `String`, `I64Vec`, `Map`) are
  not arena-managed; `lib/ring.fnc` is fixed-capacity and allocation-free.
- Only the checks listed in section 3 are inserted; C undefined behaviour
  remains reachable through unchecked operations and raw memory.
- Failures are fail-stop, not recoverable exceptions; defers and arena
  cleanup do not run after a panic; `noreturn` functions must not return.
- The compiler and generated code rely on GCC/Clang extensions and the
  platform C ABI (`__atomic_*`, extended asm, attributes, statement
  expressions, overflow builtins); there is no MSVC backend, formal proof or
  verified compiler.
- `asm` currently supports at most two outputs and four inputs. Operand,
  constraint and clobber syntax is validated, template C escapes are decoded
  for `%N` checks, and `fennec check --target` / `fennec lib --target` /
  `fennec build --target` / `fennec cross` apply bounded `cortex-m3`/`riscv32`
  constraint allowlists; template instruction syntax, modifiers, memory effects
  and clobber correctness are not validated by Fennec. Atomic operations
  require target/compiler support, and the `riscv32` target is compiled with
  `-march=rv32i` (no A extension) by default.
- `section`/`interrupt` attributes are passed to the C compiler; interrupt ABI,
  vector tables and linker placement are not validated by Fennec.
- No thread safety, signal safety or sandboxing is provided beyond the
  sequential-consistency guarantee of individual `atomic_*` operations.
- Dynamic format strings, file system access and `extern` calls are ambient
  authority and must be reviewed by the application.
- The kernel profile is a build-time feature restriction, not a formal
  guarantee that generated C is freestanding-correct on every toolchain;
  inspect the emitted C, includes, symbols and link map.
- `c-quality`, strict host compilation and hosted ASan/UBSan runs exercise
  generated C with the host toolchain; they do not replace target compilation,
  target execution, hardware timing or formal verification.
- The compiler fuzz/property harness samples generated and mutated inputs; it
  increases confidence in lexer/parser/semantic robustness but is not a proof
  of absence of compiler bugs. ASan/UBSan coverage depends on the CI Linux
  toolchain.
- The CMake Cortex-M3 example uses a simulated UART peer and a reference BSP;
  it verifies C host <-> generated library integration under QEMU, not a real
  board, UART peripheral, clock setup or production application.
