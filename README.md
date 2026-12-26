# Fennec

Fennec is a small, statically-typed programming language written in C. It
compiles to readable C, so you keep C's speed and reach while getting a
friendlier, safer surface language.

The name comes from the fennec fox: small, fast and built for a harsh
environment.

## Why Fennec exists

C is fast and portable, but it has sharp edges that bite beginners and experts
alike. Fennec keeps the machine model and removes the worst of them:

| C problem | What Fennec does |
| --- | --- |
| Header files and forward declarations | Nothing to include for the standard library; functions may be called before they are defined |
| Silent numeric surprises | `let` infers `int` / `double`; narrowing `double -> int` is a compile error |
| Strings are glued-on `char *` arrays | `string` is a real type, `+` concatenates, `==` compares contents (not pointers) |
| Manual `malloc`/`free` bookkeeping | Temporary values use an arena; `arena { ... }` scopes reclaim their allocations, and any remainder is freed at exit |
| Name clashes with the C library | User functions are emitted as `fn_<name>` |
| Cryptic errors | Every error is `file:line:col: error: ...`, followed by the source line and a caret |
| Braces and boilerplate | Blocks use `|>` ... `<|`, semicolons are optional |

Fennec is **transparent**: the generated C is plain, readable C you can inspect,
compile with any C compiler, or ship.

## Build the compiler

Requires GCC (or any C11 compiler).

```bash
# POSIX / MSYS
sh build.sh

# Windows
build.bat
```

This produces `fennec.exe` (or `./fennec`).

## Compile and run a program

```bash
fennec program.fnc          # writes program.c
gcc program.c -o program -lm
./program
```

Or let Fennec compile the generated C and run the result in one step:

```bash
fennec run program.fnc             # compiles and runs
fennec run program.fnc arg1 arg2   # extra arguments go to the program
fennec check program.fnc           # parse and type-check only (no C output)
fennec check --target cortex-m3 program.fnc
```

`fennec check` accepts several files and checks each input as its own program;
`--target <cortex-m3|riscv32>` additionally applies that target's inline-asm
constraint checks. The same `--target` flag is accepted by `fennec lib`
(`fennec lib component.fncx -o build/libfoo.a --kernel --target cortex-m3`) and
`fennec build [fennec.toml]`; a build TOML can also set `target = "cortex-m3"`.
`--target` rejects constraint letters that are not valid for that target; it
does not change the selected C compiler or build flags. It is useful in editor
tasks and pre-commit hooks. For editor support, open
`editors/vscode/` as a VS Code extension folder (or copy it into your VS Code
extensions directory); it contributes syntax highlighting for `.fnc` and
`.fncx`, bracket/indent rules and snippets. The extension has no language
server; pair it with a `fennec check <file>` task for diagnostics.

You can also choose the output file explicitly, or compile several files
together:

```bash
fennec program.fnc out.c
fennec a.fnc b.fnc -o program.c
```

For larger programs use a `fennec.toml`:

```toml
sources = ["utils.fnc", "app.fnc"]
output = "app.c"
```

```bash
fennec build            # reads ./fennec.toml
fennec build path/to/fennec.toml
```

## Build a static library for C

A Fennec component can be shipped as a static library plus a C header and
linked into an existing C project:

```bash
fennec lib component.fnc -o build/libfoo.a
```

This writes three files next to the output name:

- `libfoo.c` - the generated C (kept for auditing/reading)
- `libfoo.h` - the public C header
- `libfoo.a` - the static archive

The library inputs must not define `main`. Every non-`extern` Fennec function
is exported with the C symbol `fn_<name>`; the header also declares `F_slice`,
structs (`F_<Struct>`), enum constants, function-pointer and `Result` typedefs,
and the optional runtime hooks `fennec_runtime_init()` /
`fennec_runtime_cleanup()`. Shared typedefs in generated headers (`F_slice`
and each `Result` type) are guarded, so one C source file can include headers
from several Fennec libraries without duplicate-typedef conflicts.

Calling from C into Fennec:

```c
#include "libfoo.h"

uint16_t crc = fn_proto_crc16(data);
```

Calling back from Fennec into the C host uses the existing `extern "C"`
declaration in the Fennec source:

```fennec
extern "C" func host_note(i32 code) -> i32
```

The host provides `host_note`; the linker resolves it against the archive.
Useful flags: `--freestanding` (no libc prelude), `--cc <compiler>`,
`--ar <archiver>`, `--target <cortex-m3|riscv32>` (inline-asm target checks).
See `tests/lib/protocol.fnc` and `tests/lib/host.c` for a complete
C-host <-> Fennec library example.

Library builds use a minimal runtime: the generated C includes only the headers
and helpers the component actually uses. Allocation, files, strings, formatted
output and math are emitted only when referenced, so an allocation-free
component such as the Modbus or OTA reference library links without libc even
without `--freestanding`; `--freestanding` also removes the libc prelude.
`tests/minimal/` builds both components as freestanding libraries, checks the
generated C for forbidden runtime/libc tokens, and runs C hosts against them.

## Kernel / embedded component profile

For embedded components built as libraries, `--kernel` selects a library-only
profile with no runtime services and no libc fallback:

```bash
fennec lib component.fncx -o build/component.a --kernel
```

`--kernel` implies `--freestanding` and adds these checks:

- `main`, `print`, `printf`, `arg`/`arg_count`, `rand`, `set_allocator`,
  `set_panic_hook`, `set_output`, file helpers, allocating string/hex/base64
  helpers, `string +` and math/libm helpers are rejected at compile time;
- generated C contains no entry point, no `fennec_runtime_init` /
  `fennec_runtime_cleanup`, and no libc allocation, stdio or formatting helpers;
- runtime checks call a weak `void fennec_kernel_panic(const char *msg, int32_t line)`
  hook declared in the public header. The default implementation halts in a
  loop; a target host may provide a strong replacement.

Atomic builtins, raw `asm`, `volatile`, `arena` scopes and function
`section`/`interrupt` attributes are available in kernel libraries. The
allocation-free components `lib/modbus.fncx`, `lib/modbus_ascii.fncx`,
`lib/ota.fncx`, `lib/framing.fncx`, `lib/modbus_stream.fncx`,
`lib/crc.fncx` and `tests/kernel/atomics.fncx` are exercised by the kernel
tests in
`tests/run.ps1` and `tests/kernel_negative/`.

## Safety and audit

`SAFETY.md` states the guarantees of safe Fennec, the `unsafe` and `extern "C"`
trust boundaries, atomic and asm obligations, runtime checks and failure
behaviour, the minimal/freestanding/kernel guarantee differences, known
limitations, and a checklist for auditing emitted C.

## Cross-compile for bare-metal targets

Fennec can compile a program into a bare-metal ELF for a named target:

```bash
fennec cross app.fnc --target cortex-m3 -o build/app.elf
fennec cross app.fnc --target riscv32 -o build/app.elf
```

The command emits freestanding C next to the ELF and builds it with the
matching cross compiler and the startup/linker/support files in
`targets/<name>/`:

- `cortex-m3`: `arm-none-eabi-gcc`, Thumb-2 Cortex-M3, FLASH at 0x0 and RAM at
  0x20000000, UART0 console on the QEMU `lm3s6965evb` machine, semihosting exit
- `riscv32`: `riscv64-unknown-elf-gcc` with `-march=rv32i -mabi=ilp32`, RAM at
  0x80000000, NS16550 UART console and SiFive test finisher exit on the QEMU
  `virt` machine

The target support code provides `putchar` (UART) and
`fennec_target_exit(int)`. The emitted runtime is minimal and freestanding (no
libc): includes, type definitions and helpers are emitted only for the features
the program uses, and the generated code links with `-nostdlib` plus the
compiler's `libgcc`. A program can drive output with `set_output` and declare
the target functions as shown in `tests/targets/cross.fnc`. Run the results
with:

```bash
qemu-system-arm -M lm3s6965evb -display none -serial stdio -monitor none \
  -semihosting-config enable=on,target=native -kernel build/app.elf
qemu-system-riscv32 -M virt -bios none -display none -serial stdio -monitor none \
  -kernel build/app.elf
```

`--cc <compiler>` overrides the cross compiler. On Windows the tools come from
MSYS2 packages `mingw-w64-ucrt-x86_64-arm-none-eabi-gcc`,
`mingw-w64-ucrt-x86_64-riscv64-unknown-elf-gcc` and
`mingw-w64-x86_64-qemu`; `tests/run.ps1` adds `C:\msys64\ucrt64\bin` and
`C:\msys64\mingw64\bin` automatically and skips the QEMU tests when the tools
are missing.

### CMake Cortex-M3 example

`examples/cortex_m_cmake/` integrates the generated gateway and OTA-updater
kernel libraries into a CMake project for Cortex-M3. It reuses the external
BSP, startup and linker from `examples/cortex_m_app/`, writes the generated
`.a`/`.c`/`.h` files into the build directory, compiles and links `app.elf` and
runs it on QEMU. A simulated UART peer in the C host exercises the Modbus RTU
gateway and OTA manifest/chunks over the UART transport, including request and
ACK loopback. It needs CMake 3.20 or newer, `arm-none-eabi-gcc` and
`qemu-system-arm`; Ninja is optional.

```bash
cmake -S examples/cortex_m_cmake -B examples/cortex_m_cmake/build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=examples/cortex_m_cmake/cmake/arm-none-eabi.cmake
cmake --build examples/cortex_m_cmake/build
cmake --build examples/cortex_m_cmake/build --target run
```

Pass `-DFENNEC=/path/to/fennec` when the compiler executable is not at the
repository root. The expected QEMU output is in
`examples/cortex_m_cmake/expected.txt`. `tests/run.ps1` builds and runs this
project when CMake, the ARM toolchain and QEMU are available.

## Reference component: Modbus RTU/TCP bridge

`lib/modbus.fncx` is an allocation-free Modbus parser, builder and RTU<->TCP
converter aimed at industrial gateways that bridge legacy serial devices to
newer TCP clients. It uses only core language features and can be imported
from Fennec (`import lib.modbus`) or built as a static C library:

```bash
fennec lib lib/modbus.fncx -o build/modbus.a
```

API (exported as `fn_modbus_*` in C):

- `modbus_crc16(slice<u8> data) -> u16`: CRC-16/MODBUS (poly 0xA001, init
  0xFFFF)
- `modbus_rtu_parse(slice<u8> frame) -> Result<ModbusRtu, ModbusError>`:
  validates length, CRC, address (0..247) and function code (not 0/128);
  `data` is a view into the input frame (no copy)
- `modbus_tcp_parse(slice<u8> frame) -> Result<ModbusTcp, ModbusError>`:
  validates protocol id 0 and that the MBAP length matches the frame
- `modbus_rtu_build(address, function, data, out) -> Result<i32, ModbusError>`:
  writes an RTU frame (with CRC) into `out`
- `modbus_rtu_to_tcp(rtu, transaction, out) -> Result<i32, ModbusError>`
- `modbus_tcp_to_rtu(tcp, out) -> Result<i32, ModbusError>`

All output writes go through bounds-checked slices; a too-small `out` returns
`Err(ModbusError.NoSpace)` and nothing is allocated. The C header exposes the
result structs (`ok`, `val`, `err`) and enum constants `F_ModbusError_*`; see
`tests/cases/modbus.fnc` for a Fennec example.

`tests/modbus/fuzz.c` links the library with a deterministic xorshift fuzzer
that generates valid and mutated RTU/TCP frames, checks accepted-frame
invariants against an independent C CRC implementation, verifies RTU<->TCP
round-trips, tiny output buffers and random byte buffers. `tests/run.ps1` runs
200,000 iterations as `modbus_fuzz`; for a longer campaign build the harness
(as in the test script) and run `fuzz.exe 2000000`.

## Reference component: OTA/config TLV manifest

`lib/ota.fncx` is a second allocation-free component: a small binary manifest
format for OTA metadata or device configuration. Layout (little-endian):
16-byte header (magic `FOTA`, u16 version = 1, u16 flags, u32 payload_len,
u32 crc32 over payload) followed by TLV entries (u16 kind, u16 length, value).
All buffer access is checked; returned slices view the input and nothing is
allocated.

API (exported as `fn_ota_*` in C):

- `ota_u16le` / `ota_u32le`: little-endian readers
- `ota_crc32_byte(crc, byte)` / `ota_crc32_update(crc, data)`: incremental
  CRC-32/ISO-HDLC (poly 0xEDB88320, init/final xor 0xFFFFFFFF)
- `ota_crc32(data)`: CRC-32/ISO-HDLC convenience wrapper over the full slice
- `ota_parse(frame) -> Result<OtaManifest, OtaError>`: validates magic,
  version 1, exact payload length and CRC
- `ota_entry_at(payload, offset) -> Result<OtaEntry, OtaError>`: reads one
  TLV entry (`kind`, `value`, `next`); `NotFound` at the end
- `ota_validate(payload) -> Result<i32, OtaError>`: checks all TLV entries and
  returns their count
- `ota_find(payload, kind) -> Result<OtaEntry, OtaError>`: first entry of a kind
- `ota_value_u8/u16/u32(value)`: exact-width little-endian value readers
- `ota_tlv_write(kind, value, out)` and `ota_build(version, flags, payload, out)`:
  builders with `NoSpace` / `BadValue` / `BadVersion` errors

`tests/ota/fuzz.c` is a deterministic harness that checks CRC vectors,
build/parse/validate/walk/find/value round-trips against an independent C TLV
walker and CRC-32, header mutations, truncations, random frames and invalid
TLV payloads. `tests/run.ps1` runs 200,000 iterations as `ota_fuzz`, and
`tests/cases/ota.fnc` shows a Fennec caller.

## Reference component: COBS/SLIP framing

`lib/framing.fncx` provides allocation-free framing for legacy serial links:

- `framing_cobs_max(input)`: worst-case COBS output size
- `framing_cobs_encode/decode(input, out) -> Result<i32, FramingError>`
- `framing_slip_encode/decode(input, out) -> Result<i32, FramingError>`

Decoding validates truncated runs, zero COBS code bytes and unknown SLIP
escapes. Too-small output buffers return `FramingError.NoSpace`.

For byte-stream transports, `FramingStream` decodes COBS (`mode = 0`) or SLIP
(`mode = 1`) one byte at a time:

- `framing_stream_new(mode, max_frame) -> Result<FramingStream, FramingStreamError>`
  creates state; invalid modes or limits below 1 return `BadMode`/`BadLimit`;
- `framing_stream_feed(state, byte, out) -> Result<i32, FramingStreamError>`
  returns `Ok(0)` for no output, `Ok(1)` when `*out` holds one decoded byte, and
  `Ok(2)` at a complete frame boundary;
- `framing_stream_bytes(state)` reports the decoded length of the current
  frame, and `framing_stream_reset(state)` clears partial state;
- oversized frames return `TooLarge` and are discarded until the next frame
  delimiter; malformed COBS or SLIP input returns `BadFraming` and resynchronizes
  at a delimiter.

The component is used by the kernel, minimal-library and industrial bridge
tests.

`tests/framing/fuzz.c` checks 200,000 deterministic random COBS and SLIP
round-trips against independent C encoders; `tests/run.ps1` runs it as
`framing_fuzz`. `tests/cases/framing.fnc` is the Fennec caller.

## Reference component: Modbus TCP stream reassembly

`lib/modbus_stream.fncx` turns an arbitrary TCP byte stream into complete
Modbus TCP frames without allocating:

- `modbus_stream_new()` and `modbus_stream_reset(stream)`
- `modbus_stream_feed(stream, byte) -> Result<i32, ModbusStreamError>`:
  returns `Ok(1)` when one complete frame is ready
- `modbus_stream_pending(stream)` / `modbus_stream_frame_len(stream)`
- `modbus_stream_take(stream, out) -> Result<i32, ModbusStreamError>`:
  copies the frame out and resets the state

It validates MBAP protocol id 0 and lengths 2..254, rejects a second feed while
a frame is pending, and recovers from malformed headers. The deterministic
`tests/modbus_stream/fuzz.c` harness compares 50,000 mixed complete, truncated,
malformed and random streams with an independent C reference implementation.

## Reference component: ISO-TP transport

`lib/isotp.fncx` is an allocation-free ISO 15765-2 (ISO-TP) transport state
machine for classic 8-byte and CAN FD frames, built for kernel or bare-metal
gateway components. It separates transmit and receive state so each direction
is owned by one execution context and needs no dynamic storage:

- `isotp_tx_new(total_len, pad)` validates lengths 1..4095 and uses classic
  8-byte frames; `isotp_tx_new_fd(total_len, pad, frame_len)` accepts CAN FD
  DLC sizes `8, 12, 16, 20, 24, 32, 48, 64` and a `u32` total length.
  `isotp_tx_next` emits SF, FF or CF into a `frame_len` output slice and returns
  `Ok(2)` for a single frame or final CF, `Ok(1)` for a non-final frame,
  `Err(WaitFlow)` while waiting for flow control, `NoSpace` for a short output
  slice and `BadLength` for a short payload. SF uses the 4-bit length for
  1..7 bytes and the FD escape form (`0x00` plus length) for 8..62-byte single
  frames; FF uses 12-bit length up to 4095 and 32-bit length above that.
  Sequence numbers wrap 0..15 and unused bytes are filled with `pad`.
- `isotp_tx_flow` consumes an 8-byte FC frame: CTS (`0`) stores block size and
  STmin and returns `Ok(1)`, WAIT (`1`) returns `Ok(0)`, OVFLW (`2`) returns
  `FlowOverflow`, and malformed or failed flow-control input moves the sender
  to a failed state with `BadFlow`. `isotp_stmin_us(stmin)` decodes the
  standard 0..127 ms range, 100..900 us (`0xF1..0xF9`) and reserved values as
  127000 us. Getter functions expose transmit state, including
  `isotp_tx_frame_len` and `isotp_tx_stmin_us`.
- `isotp_rx_new` / `isotp_rx_reset` manage receive state;
  `isotp_rx_feed(frame, out)` accepts classic and CAN FD DLC lengths, returns
  `Ok(1)` after partial data and `Ok(2)` on completion, copies payload bytes
  directly into `out`, validates SF length 1..7 or FD-escape 8..62, FF length
  8..4095 (12-bit) or above 4095 (32-bit), and CF sequence numbers, and rejects
  unexpected FC, SF or FF frames during a transfer. A sequence or framing
  error poisons the receive state until reset.
- `isotp_fc_build(out, status, block_size, stmin, pad)` builds an 8-byte flow
  control frame.
- `IsotpFcTx` / `isotp_fc_tx_new(block_size, stmin)` is a receiver-side helper
  for emitting flow control while consuming a multi-frame message.
  `isotp_fc_tx_on_ff` arms the first CTS, `isotp_fc_tx_on_cf(complete)` counts
  the block and re-arms at each block boundary, and
  `isotp_fc_tx_take(out, pad)` returns `Ok(0)` when no FC is pending, `Ok(1)`
  after writing a CTS frame, or `NoSpace` while keeping the pending flag set.
  `_pending`, `_block_remaining`, `_sent`, `_stmin_us` and `_reset` expose
  helper state; `isotp_fc_tx_wait(out, pad)` builds a WAIT frame and
  `isotp_fc_tx_overflow(f, out, pad)` builds OVFLW and clears pending state.
  The helper does not access the bus or enforce STmin timing; the host still
  schedules frames using the decoded delay and CAN identifiers.

The output buffer for a multi-frame receive must keep capacity for the full
announced length on every CF; shrinking it returns `NoSpace` instead of writing
out of bounds. The host supplies CAN identifiers, filters, bus arbitration,
transmit pacing using the decoded STmin, inter-byte deadlines and transport
concurrency, and must not share one state object across concurrent contexts.
Classical CAN and CAN FD DLC up to 64 bytes, normal 11-bit addressing and
single-frame/single-connection state are the supported scope; ISO-TP extended
addressing is not implemented. The deterministic `tests/isotp/fuzz.c` harness
checks 20,000 transmit/receive round-trips with WAIT and block boundaries,
20,000 randomized flow-control frames and 100,000 receive sequences against an
independent C reference model; `tests/isotp/fuzz_fd.c` adds 3,000 CAN FD
round-trips and 100,000 mixed classic/FD receive sequences. `tests/isotp/host.c`
covers frame bytes, padding, block waits, sequence wrap, error states, STmin
decoding, FD single-frame/FF32 handling, reset and `IsotpFcTx` CTS/WAIT/OVFLW
flow-control emission with block re-arm and short-output handling (80 checks);
`tests/run.ps1` builds it as `isotp`, `isotp_fuzz`, `isotp_fd_fuzz`,
`minimal_isotp` and `kernel_isotp`, and Linux CI runs the fuzzers under
ASan/UBSan.

## Industrial bridge example

`examples/industrial_bridge/bridge.fncx` combines the three components into a
kernel-profile gateway component: legacy SLIP-framed Modbus RTU is decoded and
converted to Modbus TCP, while an upstream TCP byte stream is reassembled and
converted back to SLIP-framed RTU. It is allocation-free and has no libc
dependency:

```bash
fennec lib examples/industrial_bridge/bridge.fncx -o build/bridge.a --kernel
gcc -std=c11 -I build tests/industrial_bridge/host.c build/bridge.a -o build/bridge
./build/bridge
```

`tests/industrial_bridge/host.c` is the simulated C gateway host, and
`tests/run.ps1` builds and checks it as `industrial_bridge`.

## Industrial case: RS-485 Modbus RTU <-> Modbus TCP gateway

`examples/modbus_gateway/gateway.fncx` is a single-slave gateway state machine
for an existing RS-485 device exposed to a Modbus TCP client. It is built with
`--kernel`, keeps all state in fixed buffers and uses no allocation or libc:

- configuration maps one TCP unit id to one RTU slave address and restricts
  access to one register window (`base`, `max_registers`); invalid
  configuration is rejected by `gw_config_ok` and every entry point;
- supported requests are Read Holding Registers (03), Read Input Registers
  (04), Write Single Register (06) and Write Multiple Registers (16); other
  functions and out-of-window addresses receive synthesized Modbus exceptions
  (01, 02, 03) instead of reaching the serial bus;
- TCP bytes are reassembled with `modbus_stream`; malformed MBAP headers are
  rejected and the stream resets, while one outstanding transaction is kept
  from TCP request through RTU response;
- the RTU response is validated for configured slave address, function code,
  echo/byte-count/length consistency and CRC before being mapped back to the
  original TCP transaction id and unit id;
- corrupt or mismatched RTU frames return `BadResponse` but leave the pending
  transaction intact so serial noise does not abort it;
- `gw_on_timeout` retries the stored RTU request up to `max_retries` times,
  then returns an exception 0x0B gateway target failure to the TCP client;
- the last completed response is cached by TCP transaction id, unit, function
  and request bytes; an immediate retransmission of the same request replays
  the cached TCP response without touching the RTU bus, including write
  requests, local exceptions and timeout exceptions; only the last completed
  transaction is retained;
- a ready TCP response must be taken before new input is accepted
  (`ResponsePending`); input while a transaction is in flight returns `Busy`;
- `gw_reset` clears the stream, transaction, retry count, pending response and
  duplicate cache so the host can recover on client disconnect or transport
  reset;
- the C host owns RS-485 direction control and real timeouts; it must buffer
  new TCP requests while `gw_busy` is true and enforce a deadline for partial
  MBAP frames using `gw_stream_pending`, calling `gw_reset` on expiry.

```bash
fennec lib examples/modbus_gateway/gateway.fncx -o build/gateway.a --kernel
gcc -std=c11 -I build tests/modbus_gateway/host.c build/gateway.a -o build/gateway
./build/gateway
gcc -std=c11 -O2 -Wall -Wextra -I build tests/modbus_gateway/fuzz.c build/gateway.a -o build/gateway_fuzz -lm
./build/gateway_fuzz
```

`tests/modbus_gateway/host.c` exercises a fragmented TCP request, RTU address
mapping, write single/multiple responses, register-window protection,
unsupported-function exceptions, retries followed by timeout exception,
bad-CRC noise recovery, malformed MBAP recovery, wrong-unit rejection,
duplicate-request replay for reads, writes and timeout exceptions, cache
invalidation, partial-frame reset and `gw_reset` recovery.
`tests/modbus_gateway/fuzz.c` drives 100,000 randomized operations covering
valid requests, local exceptions, timeout sequences, corrupted responses,
random byte streams, partial frames, duplicate replay and invalid
configurations. Both the gateway and the fuzz harness are built and checked as
`modbus_gateway` and `modbus_gateway_fuzz` by `tests/run.ps1`; Linux CI also
rebuilds the generated C and runs the fuzz harness under ASan/UBSan.

`tests/modbus_gateway_interop/host.c` adds an independent interoperability check
using the real `libmodbus` C client: a loopback Modbus TCP server runs the
generated gateway library while the client issues read and write requests and
handles the gateway's synthesized exceptions. It covers nine operations,
including both local and forwarded exception paths, through the public C ABI
with no changes to the Fennec component. `tests/run.ps1` builds it as
`modbus_gateway_interop` when the host compiler can find `<modbus/modbus.h>`
and skips it otherwise; Windows links `-lmodbus -lws2_32`, Unix links
`-lmodbus -pthread`. CI installs `libmodbus` on Windows and Linux. The
dependency is test-only: the generated gateway remains allocation-free and has
no `libmodbus` dependency.

## Modbus ASCII and CRC helpers

`lib/modbus_ascii.fncx` is a kernel-profile ASCII Modbus framing component for
serial links that carry `:`-delimited hex frames with CR/LF and an LRC byte. It
provides `modbus_ascii_lrc`, `modbus_ascii_hex_val`/`modbus_ascii_hex_digit`,
`modbus_ascii_encode` and `modbus_ascii_decode`. The decoder validates the
start/end delimiters, even hex length, hex digits, minimum frame length, LRC and
output capacity, returning `BadStart`, `BadEnd`, `OddLength`, `BadHex`, `BadLrc`,
`BadLength`, `TooShort` or `NoSpace`. `tests/modbus_ascii/host.c` checks valid
and malformed frames, and `tests/modbus_ascii/fuzz.c` runs 100,000 deterministic
encode/decode/error cases plus malformed and random inputs; both are wired into
`tests/run.ps1` and the fuzz harness also runs under ASan/UBSan in Linux CI.

`lib/crc.fncx` is an allocation-free CRC module with CRC-8/SMBUS, CRC-16/CCITT-
FALSE and CRC-32/ISO-HDLC helpers (`crc8`, `crc16_ccitt`, `crc32` and their
`*_update`/`*_byte` forms). `tests/crc/host.c` checks the standard `123456789`
vectors, incremental updates over split slices and empty input; it is built as
`kernel_crc` in `tests/run.ps1`.

## Industrial case: streaming OTA/FOTA upload

`examples/ota_updater/updater.fncx` is a kernel-profile byte-stream state
machine for accepting a FOTA-framed package over an arbitrary serial or network
transport without storing the whole payload in component memory:

- `upd_new(max_payload)` creates state; `upd_reset(state)` clears the partial
  header, payload progress and error state while keeping `max_payload`;
- `upd_feed(state, byte) -> Result<i32, UpdError>` accepts one byte at a time:
  `Ok(0)` consumes a header byte (or finishes an empty payload), `Ok(1)` means
  the host must append this payload byte to its own buffer, and `Err` reports
  `BadMagic`, `BadVersion`, `TooLarge` or `BadCrc`;
- the 16-byte header is validated before payload acceptance, CRC-32 is updated
  incrementally with `ota_crc32_byte`, and `phase` is `0` header, `1` payload,
  `2` ready or `3` failed; `Ready`/`Failed` reject further feeds with
  `BadState` until `upd_reset`;
- getters expose `phase`, `flags`, `total_len`, `received`, `expected_crc` and
  `crc`;
- `ota_policy_check(payload, header_flags, device) -> Result<OtaPolicyInfo, OtaPolicyError>`
  validates policy TLVs: `1` hardware id (u32), `2` image version (u32), `3`
  rollback floor (u32) and `4` non-empty firmware bytes. It rejects malformed
  or duplicate TLVs, missing fields, wrong hardware, required/forbidden flag
  violations, versions not newer than `device.current_version`, rollback
  floors below `device.rollback_floor`, and floors above the image version;
- `OtaAB` is a two-slot staging/commit state machine:
  `ota_ab_new(active_slot, ver_a, ver_b, valid_mask, rollback_floor)`,
  `ota_ab_begin`, `ota_ab_stage_ready`, `ota_ab_abort`, `ota_ab_commit`,
  `ota_ab_confirm`, `ota_ab_rollback`, `ota_ab_export` and `ota_ab_import`.
  `begin` invalidates the target slot before the host overwrites it and exposes
  a persistable safe state in exported metadata; `stage_ready` accepts only a
  newer policy-approved version with a floor at least the current floor;
  `commit` switches the active slot and enters a trial state without moving the
  rollback floor; `confirm` applies the staged floor; trial rollback
  invalidates the rejected image and returns to the previous slot; idle
  rollback requires a valid target whose version is at least the rollback
  floor. Exported records are 52 bytes (`OAB1` magic plus CRC-32); import
  accepts stable or trial records only.
- `ota_boot_decide(ab, boot_slot, active_ok, other_ok, stage_ok, trial_started)`
  centralizes boot selection as a pure decision helper returning `OtaBoot`
  (`action`, `slot`, `boot_slot`, `trial_started`, `persist`, `active`,
  `state`, `ver`, `rollback_floor`, `mask`). Its actions are stable, stable
  repair, trial, rollback, rollback due to bad image and failed. A pending
  trial starts only after its marker is persisted, a failed trial rolls back
  and invalidates the rejected slot, and a corrupted active slot can fall back
  to a valid slot only when its version is at least the rollback floor. The
  helper updates the in-memory `OtaAB`; the host persists the returned metadata
  when `persist` is set.

The host wires `lib/framing.FramingStream` decoded bytes into `OtaUpdate`,
validates a `Ready` payload with `ota_policy_check`, writes the inactive slot,
and moves `OtaAB` through staging, trial and confirmation. The host owns flash
and boot selection, must persist the post-`begin` safe metadata before erasing
the inactive slot and the trial record before switching boot slots, and must
still verify a cryptographic signature and secure-boot/anti-rollback policy.
CRC-32 provides integrity only.

```bash
fennec lib examples/ota_updater/updater.fncx -o build/updater.a --kernel
gcc -std=c11 -I build tests/ota_updater/host.c build/updater.a -o build/updater
./build/updater
gcc -std=c11 -O2 -Wall -Wextra -I build tests/ota_updater/fuzz.c build/updater.a -o build/updater_fuzz -lm
./build/updater_fuzz
```

`tests/ota_updater/host.c` checks split delivery, incremental CRC, host-side
payload storage, `lib/ota` manifest parsing, empty payloads, partial headers,
`TooLarge`, bad magic/version/CRC and reset behavior, plus policy rejection
cases, COBS/SLIP streaming integration, A/B staging/commit/confirm/rollback
and record corruption. `tests/ota_updater/fuzz.c` drives 100,000 randomized
OTA frames against an independent C reference state machine and CRC
implementation, then 100,000 streaming framing cases, 100,000 policy cases and
20,000 A/B state-machine runs (10 operations each, with export/import and
corruption checks) against independent C references. The runner cases are
`ota_updater`, `ota_updater_fuzz`, `ota_installer` and
`ota_installer_powerloss`; Linux CI also runs the fuzz harness, installer host
and power-loss host under ASan/UBSan. CRC-32 is integrity only: the host must
still verify a cryptographic signature and commit to flash atomically only
after `Ready`, policy validation and the A/B state machine approve the image.

`lib/ota.fncx` also provides `ota_policy_verify(payload, header_flags, device,
auth)` with `OtaAuth { key_id, key, required }` for optional HMAC-SHA256
authentication. Signature TLV kind `5` has a 36-byte value: a little-endian
32-bit `key_id` plus a 32-byte HMAC-SHA256 tag over the payload with the
signature TLV removed. It rejects duplicate signature TLVs, a mismatched
`key_id` (`WrongKey`), or a bad tag (`BadSignature`); a missing signature is
allowed unless `auth.required` is non-zero. `tests/ota_auth/` checks these
paths.

## Ed25519 OTA signatures

`lib/sha512.fncx` is an allocation-free SHA-512 implementation with one-shot
`sha512`, incremental `sha512_new`/`sha512_update`/`sha512_final`, and explicit
`Sha512Error` results. `lib/ed25519.fncx` builds on it to provide RFC 8032
Ed25519 verification only (no signing or key generation). `ed25519_verify`
checks a 64-byte signature against a 32-byte compressed public key;
`ed25519_verify2(sig, first, second, public_key)` verifies a message presented
as two slices. Verification rejects non-canonical signature `R`, non-canonical
scalar `S` (`S >= L`), and non-canonical public keys before returning 1 for a
valid signature or 0 otherwise. Both libraries are kernel-profile compatible
and use no heap or libc.

`lib/ota_ed25519.fncx` integrates the verifier with policy validation through
`OtaEd25519Auth { key_id, public_key, required }` and
`ota_policy_verify_ed25519(payload, header_flags, device, auth)`. The signature
TLV still uses kind `5`, but its 68-byte value is a little-endian `key_id`
followed by the 64-byte Ed25519 signature. The signed message is the complete
payload with that signature TLV omitted, so the signature may appear before,
between or after the policy TLV fields. A duplicate kind returns
`DuplicateKind`, a key id mismatch returns `WrongKey`, and a malformed length,
invalid key length or failed verification returns `BadSignature`; a missing
signature returns `MissingSignature` only when `auth.required` is non-zero.
Policy errors are reported before signature checks.

`tests/ed25519/host.c` covers SHA-512 known vectors including streaming splits
over multiple blocks and RFC 8032 test vectors, split-message verification,
tampered signatures/messages/public keys, wrong lengths and non-canonical
encodings (40 checks). `tests/ota_ed25519/host.c` covers signed payloads with
the signature at the beginning, middle and end, `ota_build`/`ota_parse` round
trips, policy failures, wrong keys, tampering, duplicate signatures and
optional/required unsigned payloads (26 checks). `tests/run.ps1` builds them as
`ed25519` and `ota_ed25519`; both are in the generated-C quality gate, and Linux
CI also runs both hosts under ASan/UBSan. These libraries are verification
primitives: the host still owns trusted key storage, key rotation/revocation,
secure boot, anti-rollback enforcement and atomic flash commits.

## Integrated case: dual-bank OTA host and boot rollback

`tests/ota_installer/host.c` is a complete C host reference for the updater and
A/B components. It simulates a dual-bank flash device, a persistent 52-byte
`OtaAB` metadata record, a boot-slot selector and a small staging buffer:

- COBS- and SLIP-framed FOTA packages are streamed through `FramingStream`
  into `OtaUpdate`; the host stores only the decoded policy payload, runs
  `ota_policy_check`, extracts the firmware bytes and computes the flash image
  CRC before touching the inactive bank.
- The metadata write order is explicit: persist the post-`begin` safe record
  before erasing or programming the inactive slot, persist the trial record
  after `commit`, and switch the boot selector only after the trial record is
  durable. A trial boot writes a persistent `trial_started` marker before
  launching, while `confirm` persists the stable record and raises the
  rollback floor. Boot decisions are delegated to `ota_boot_decide` rather
  than duplicated in the C host.
- The test snapshots and reboots copies of flash at multiple power-loss points:
  after `begin`, during a partial erase/program, after `commit` but before the
  trial record is written, after the trial record is written but before the
  boot selector changes, on a corrupted trial image, and after one or more
  failed trial boots. The loader rolls back to the previous valid slot in all
  unsafe cases; once a trial is confirmed it boots the new slot and rejects
  idle rollback below the raised floor.
- The scenarios upgrade from v1 to v2 with confirmation, then stage v3 and
  simulate a firmware crash before confirmation, causing rollback to v2 with
  the rejected slot marked invalid.

`tests/ota_installer/powerloss.c` adds a byte-level power-loss simulation over
a two-slot NOR journal. Each metadata slot is 64 bytes with a 52-byte `OAB1`
record, sequence byte and CRC, programmed 60 bytes at a time; bank headers carry
`FWI1`, length, CRC and firmware, and a two-byte non-erased marker records a
started trial. The test cuts every programmed byte at metadata begin (61
points), bank programming (109), trial record (61), rollback record (61) and
confirm record (61), then checks partial trial markers, a corrupted trial
image, corrupted active-slot fallback and boot decisions through
`ota_boot_decide`. It verifies 498 checks and leaves either the old or the new
image bootable at every cut.

### OTA over ISO-TP integration

`tests/ota_isotp/host.c` includes `isotp.h` and `updater.h` in one C
translation unit and links `lib/isotp.fncx` with `examples/ota_updater/updater.fncx`.
A 160-byte v2 firmware package (188-byte policy payload) is sent through two
complete transports:

- COBS over classic 8-byte ISO-TP with 37-byte chunks, block size 3 and 5 ms
  STmin: 6 segmented messages, 34 frames and 11 flow-control frames;
- SLIP over CAN FD 64-byte frames with 80-byte chunks, block size 2 and 200 us
  STmin: 3 messages, 5 frames and 2 flow-control frames.

For each chunk the host drives the ISO-TP sender, feeds each frame into
`IsotpRx` and the `IsotpFcTx` helper, decodes the reassembled bytes through
`FramingStream`, stores payload bytes from `OtaUpdate`, then validates the
result with `ota_policy_check` and runs `OtaAB` through begin, stage-ready,
commit/trial and confirm. Both links carry 206 wire bytes and the host verifies
22 checks, including recovered policy/firmware bytes, A/B trial state and the
raised rollback floor after confirmation.

The runner cases `ota_installer`, `ota_installer_powerloss` and `ota_isotp`
build `examples/ota_updater/updater.fncx` with `--kernel` and run the C hosts;
Linux CI also runs the hosts and the updater fuzzer under ASan/UBSan. These are
executable integration examples, not a production bootloader: a real device
still needs hardware flash drivers, atomic/fail-safe metadata writes,
power-fail-safe boot logic, watchdog supervision, secure boot/signature
verification and a trusted rollback-floor policy outside the application image.
The power-loss tests are deterministic software simulations, not measurements
of a physical NOR device or brown-out timing.

### External Cortex-M3 integration example

`examples/cortex_m_app/` is a complete external C project that uses generated
Fennec kernel libraries without the compiler's `targets/` support files. It
provides its own `bsp/startup.S`, `bsp/linker.ld`, `bsp/bsp.c` (UART0 output and
semihosting exit), `include/bsp.h`, `main.c`, `Makefile` and `expected.txt`.
The build generates `gateway.c`/`gateway.h` from `examples/modbus_gateway/` and
`updater.c`/`updater.h` from `examples/ota_updater/`, includes both headers in
one C translation unit and cross-compiles all C with `arm-none-eabi-gcc` under
strict warnings. The QEMU program exercises the Modbus RTU/TCP gateway
including a cached duplicate request and the streaming OTA updater plus TLV
manifest validation:

```bash
make -C examples/cortex_m_app FENNEC=../../fennec all
make -C examples/cortex_m_app FENNEC=../../fennec run
```

On Windows pass `FENNEC=../../fennec.exe` if the compiler binary has that name.
This is an external BSP and linker proof on `lm3s6965evb`, not a vendor board
port or a claim that the generated C is correct for every Cortex-M device.

### Secure OTA on Cortex-M3

`examples/cortex_m_ota/` is a second external Cortex-M3 QEMU project built
around one generated kernel library, `secure_ota.fncx`. The component imports
`lib.isotp`, `lib.ota_ed25519` and `examples/ota_updater/updater.fncx`, so one
generated `secure_ota.c`/`.h`/`.a` contains ISO-TP, COBS/SLIP framing, streaming
OTA update, Ed25519 policy verification, OtaAB staging and `OtaBoot` decisions
without duplicate-symbol conflicts. Its C host owns the UART/QEMU test logic, a
dual-bank NOR flash model and RFC 8032 signature fixtures. The QEMU program
transfers a signed policy over classic 8-byte CAN with COBS and over CAN FD
with SLIP, rejects tampered, wrong-key and unsigned-required images, malformed
policy flags/hardware/key lengths, and unterminated, truncated or trailing-edge
framing data, then drives OtaAB/OtaBoot through byte-level power-loss cuts for
begin, bank programming, trial metadata, rollback and confirmation, plus a
corrupted trial image, an anti-rollback rejection and a corrupted confirmed
image fail-closed. It reports 437 checks.

```bash
make -C examples/cortex_m_ota FENNEC=../../fennec all
make -C examples/cortex_m_ota FENNEC=../../fennec run
```

This project proves the generated component and boot decisions on QEMU; it is
still not a secure boot implementation, flash driver, production bootloader or
hardware power-loss qualification.

Run both test suites with one command (Windows, PowerShell):

```bash
fennec test             # runs tests/run.ps1 and tests/negative.ps1
fennec test path/to/tests
```

## A first program

```fennec
func main() |>
    let gravity = 9.81;
    print("Gravity is %f\n", gravity);
<|
```

## Language tour

### Blocks

A block opens with `{` and closes with `}`. The classic `|>` / `<|` markers are
still accepted as a compatibility alias and can be mixed with braces. Blocks
are used for function bodies, `if` / `else` branches, loops, `match` arms,
`switch` cases and `unsafe` sections. Note: struct literals such as `Point{ x: 1,
y: 2 }` keep their `{ field: value }` form, so a match subject that is a bare
identifier (`match c { ... }`) is never confused with a struct literal.

### Variables

```fennec
let count = 10;              // int (i32)
let ratio = 2.5;             // f64
let name  = "Fennec";        // string
let small: u8 = 200;         // explicit sized type
```

The type is inferred from the value, or written with `let name: Type = value`.
Numeric types are explicit and fixed-width:

| Kind | Types |
| --- | --- |
| signed integers | `i8`, `i16`, `i32` (`int`), `i64` |
| unsigned integers | `u8`, `u16`, `u32`, `u64` |
| floating point | `f32`, `f64` (`double`) |
| other | `bool`, `string` |

`+ - * / %` work on numbers; `/` on two integers truncates (C semantics), use a
float operand for fractional division. `%` is integer-only. Literals must fit
their declared type, and narrowing (`f64 -> int`) is a compile error unless you
ask for it with an explicit cast:

```fennec
let raw = 7.9
let n = raw as i32            // 7
print("%d %d\n", 12 & 10, 1 << 4)
```

Bitwise `& | ^ << >> ~` work on integers. An operator at the start of a new
line does not continue the previous expression; keep binary operators at the
end of a line when an expression spans lines.

```fennec
let x = 10;
x = 2.5;                     // error: cannot assign f64 to an int variable
let bad: i8 = 300;           // error: literal does not fit in i8
```

### Bindings and destructuring

`let` accepts struct and array patterns in addition to a single name. Patterns
copy bound fields or elements by value; a bound slice remains a tracked view.

```fennec
struct Point |> x: int; y: int <|
struct Line |> a: Point; b: Point <|

let line: Line = Line{ a: Point{ x: 3, y: 4 }, b: Point{ x: 10, y: 20 } };
let Line { a: Point { x: ax, y: ay }, b: Point { x: bx, y: by } } = line;
let Point { x, y: renamed } = Point{ x: 2, y: 40 };   // shorthand and rename
let Point { x: ignored, y: _ } = line.a;              // _ discards a value
let coords: array<int, 2> = [11, 22];
let [left, right]: array<int, 2> = coords;             // needs a type
print("%d %d\n", ax + bx, left + right);
```

Fields can be nested, renamed or ignored with `_`; `_` cannot be used as a
shorthand field name. An array pattern must match the array length and needs an
explicit type annotation. Duplicate binding names, unknown fields, mismatched
struct types, mismatched array lengths and attempts to bind references are
compile errors. `let _ = expr;` evaluates `expr` and discards it. `if let`,
`while let` and `Ok(...)`/`Err(...)` match arms accept the same nested patterns.

### Functions

```fennec
func add(int a, int b) -> int |>
    return a + b;
<|
```

Functions may be used before they are defined. `func main() |>` needs no return
type and is the entry point.

### Conditions and loops

```fennec
if n % 2 == 0 |>
    print("even\n");
<| else if n > 10 |>
    print("big odd\n");
<| else |>
    print("odd\n");
<|

while i < 3 |>
    i = i + 1;
<|

for n in 0..10 |>          // 0,1,...,9
    print("%d\n", n);
<|

for x in nums |>           // each element of an array or slice
    print("%d\n", x);
<|
```

`if let` and `while let` test and bind a `Result` in one step:

```fennec
if let Ok(v) = parse(text) |>
    print("value %d\n", v);
<| else |>
    print("failed\n");
<|

while let Ok(item) = next() |>
    consume(item);
<|
```

### Strings

`string` is first class. `+` concatenates and comparisons compare contents.

```fennec
let who = "world";
let line = "Hello, " + who + "!";
if line == "Hello, world!" |>
    print("matched\n");
<|
print("%d\n", len(line));
```

### Arrays

Fixed-size arrays carry their length in the type and are bounds-checked:

```fennec
let nums: array<int, 5> = [10, 20, 30, 40, 50];
nums[1] = 99;
print("%d %d\n", len(nums), nums[1]);     // 5 99
// nums[5] aborts at run time: "index 5 out of bounds [0,5)"
```

### Slices

A slice is a checked view over an array (or another slice). Slicing uses
`lo..hi` (half-open) and is checked at run time:

```fennec
let s: slice<int> = nums[1..4];    // elements 1,2,3
s[0] = 7;                          // writes back into nums[1]
print("%d\n", len(s));             // 3
```

Arrays cannot be passed to or returned from functions; use `slice<T>`.

### Structs

```fennec
struct Point |> x: int; y: int <|

let p: Point = Point{ x: 3, y: 4 };
p.x = p.x + 1;
print("%d %d\n", p.x, p.y);        // 4 4
```

Structs may refer to each other in any order; the compiler emits them in
dependency order. A by-value cycle (a struct containing itself) is an error.

### Enums and match

```fennec
enum Color |> Red, Green, Blue <|

let c: Color = Color.Green;
match c |>
    Color.Red   => |> print("red\n")   <|
    Color.Green => |> print("green\n") <|
    Color.Blue  => |> print("blue\n")  <|
    _           => |> print("other\n") <|
<|
```

Enum values are plain integers at run time; a `match` with no guards compiles to
a C `switch`.

An arm may add a guard, evaluated only when the pattern matches:

```fennec
match n |>
    0          => |> print("zero\n")  <|
    _ if n < 0 => |> print("neg\n")   <|
    _ if n < 10=> |> print("small\n") <|
    _          => |> print("big\n")   <|
<|
```

### defer

`defer` runs a statement when the function returns (in reverse order), on every
exit path. It is allowed only at the top level of a function body.

```fennec
func work() -> void |>
    defer print("cleanup\n");
    print("work\n");
<|
// prints: work
//         cleanup
```

### Result and `?`

`Result<T, E>` models success (`Ok`) or failure (`Err`). Constructing is via
`Ok(value)` / `Err(error)`; the concrete `T` and `E` come from the annotated
variable or the return type. `?` yields the success value, or returns the error
from the enclosing function early.

```fennec
func divide(int a, int b) -> Result<int, string> |>
    if b == 0 |>
        return Err("division by zero");
    <|
    return Ok(a / b);
<|

func twice(int a, int b) -> Result<int, string> |>
    let q: int = divide(a, b)?;    // on Err, returns Err from twice
    return Ok(q * 2);
<|
```

Inspect a result with `.ok` (bool), `.val` (T) and `.err` (E):

```fennec
let r: Result<int, string> = divide(10, 2);
if r.ok |> print("=%d\n", r.val); <|
else      |> print("error: %s\n", r.err); <|
```

Or match on it, binding the payload:

```fennec
match divide(10, 2) |>
    Ok(v)  => |> print("=%d\n", v) <|
    Err(e) => |> print("error: %s\n", e) <|
<|
```

`Ok(...)` / `Err(...)` patterns require a `Result` subject; `Ok()` or `Ok(_)`
ignores the payload. Each kind may appear at most once, and `_` may stand in for
the other branch.

`?` is only allowed inside a function returning a `Result` with the same error
type. A payload may be a number, `bool`, `string`, `slice`, enum or another
`Result`; by-value struct/array payloads are not supported yet, and
`return expr?` should be written `return Ok(expr?)`.

Note: `?`, `if let`/`while let` and `Result` match patterns use GCC/Clang
extensions (`__typeof__`, statement expressions), so generated C for programs
that use them must be compiled with GCC or Clang (not MSVC). Programs without
them stay plain C11.

### Imports

The common headers (`stdio.h`, `stdlib.h`, `string.h`, `math.h`) are always
available. Add other C headers explicitly:

```fennec
import stdint.h
import "my_header.h"
```

An import that ends in `.h` is a C header and becomes `#include <...>`. Any
other import is a Fennec module: the compiler loads it recursively, before the
importing file, and a module is loaded only once.

```fennec
import mathx            // mathx.fncx, then mathx.fnc next to this file
import "lib/util"       // lib/util.fncx, then lib/util.fnc
import "lib/util.fnc"   // same file, written out
```

Dotted names map to directories (`import lib.util` looks for `lib/util.fncx`,
then `lib/util.fnc`). Imports resolve relative to the importing file first,
then the working directory. For each candidate location the compiler tries
the `.fncx` extension before `.fnc`.

A `.fncx` file is a module-only Fennec source file: it is compiled and merged
exactly like a `.fnc` module, but it must not define `main`. A program whose
top-level input is a `.fncx` file with `main`, or that imports such a file, is
rejected by the compiler.

### Calling C

Declare a C function with `extern`. It has no body; calls use the C name
directly, and its prototype is emitted for the C compiler:

```fennec
extern "C" func puts(string s) -> int

func main() |>
    puts("hello from C");
<|
```

`extern func ...` (without `"C"`) is equivalent. An `extern` function cannot be
`main`, and it must match the real C prototype (types included) or the generated
C will not compile. A trailing `...` makes an extern variadic, and it then needs
at least one fixed parameter:

```fennec
extern "C" func printf(string fmt, ...) -> i32
```

### Safe references and borrow checking

`ref<T>` is a shared reference and `refmut<T>` is an exclusive mutable
reference. Outside `unsafe`, `&place` creates a `ref<T>` and `&mut place`
creates a `refmut<T>`:

```fennec
func bump(refmut<int> r) |>
    *r = *r + 1
<|

func main() |>
    let x: int = 10
    let r: ref<int> = &x
    print("%d\n", *r)
    if true |>
        let m: refmut<int> = &mut x
        bump(m)
    <|
    print("%d\n", x)
<|
```

A mutable reference can be passed where a shared reference is expected.
References are non-escaping: they cannot be stored in structs, arrays, slices,
`Result` values, globals or function-pointer signatures, or returned from
functions. Borrows are tracked lexically until the reference variable leaves
scope. You cannot mutate or mutably borrow a place while it is borrowed, and
shared and mutable borrows conflict unless they cover disjoint struct fields.
Passing `&x` directly to a call is a temporary borrow that ends after that
call; the compiler also clears temporary borrows at expression boundaries.
`ref<void>`, nested references, references to arrays and references to
references as fields are rejected.

This is a local borrow checker, not a full ownership system: there is no
move/drop semantics, and raw pointers, slices and values obtained through
`unsafe` or `extern` are not tracked across their backing storage's lifetime.
See the status notes below and `SAFETY.md`.

### Raw pointers and unsafe

`ptr<T>` is a real C pointer. Raw pointer dereference `*`, indexing a pointer,
pointer arithmetic and casts involving pointers are raw operations and must be
inside `unsafe |> ... <|`. Inside `unsafe`, `&place` produces a raw `ptr<T>`
(or `&mut place` produces a checked `refmut<T>`):

```fennec
func swap(ptr<i32> a, ptr<i32> b) |>
    unsafe |>
        let t: i32 = *a
        *a = *b
        *b = t
    <|
<|

func main() |>
    let x: i32 = 1
    let y: i32 = 2
    unsafe |>
        swap(&x, &y)
    <|
    print("%d %d\n", x, y)
<|
```

`null` is the null pointer and needs a pointer annotation
(`let p: ptr<i32> = null`). `sizeof(T)` and `offsetof(T, field)` return `u64`.
`struct packed Name |> ... <|` emits `__attribute__((packed))`, and `volatile T`
adds the C `volatile` qualifier, both useful when talking to hardware or C
libraries. A field may also be read or written through a pointer to a struct
(`b.len` where `b: ptr<Buffer>`); this is null-checked and needs no `unsafe`.

### Atomics, asm, interrupts and arena scopes

Raw atomics use GCC/Clang atomic builtins and require `unsafe`; all operations
are sequentially consistent (`__ATOMIC_SEQ_CST`):

```fennec
unsafe |>
    atomic_store(p, 10)
    let old: i32 = atomic_add(p, 1)       // fetch-add, returns old value
    let prev: i32 = atomic_cas(p, 11, 20) // compare-and-swap, returns observed value
<|
```

The builtins are `atomic_load(p)`, `atomic_store(p, v)`, `atomic_xchg(p, v)`,
`atomic_add/sub/or/and/xor(p, v)`, `atomic_cas(p, expected, desired)` and
`atomic_fence()`. They operate on 8/16/32/64-bit integers, `bool`, or pointers;
add/sub/bitwise forms require an integer target. No C11 `<stdatomic.h>` type is
required in Fennec source.

`asm` takes a template string literal and optional clobbers plus ordered
`(constraint, operand)` pairs with up to two outputs and four inputs:

```fennec
unsafe |>
    let out: i32 = 0
    let r: i32 = asm("mov %1, %0", "=r", &out, "r", value, "cc, memory")
    let k: i32 = asm("mov $7, %0", "=r", &out, "cc")
    let a: i32 = 10
    let b: i32 = 20
    let c: i32 = 30
    let first: i32 = asm("mov %2, %0; mov %2, %1", "=r", &a, "=r", &b, "r", value)
    let sum: i32 = asm("mov %1, %0; add %2, %0; add %3, %0",
                       "=&r", &out, "r", a, "r", b, "r", c, "cc")
<|
```

Forms are `asm(template)`, `asm(template, clobbers)`, and
`asm(template, constraint1, operand1, constraint2, operand2, ... [, clobbers])`.
Each constraint is a string literal: output constraints start with `=` or `+`
and inputs do not; outputs come first, at least one output is required, and
there are at most two outputs and four inputs. Output operands are non-void raw
pointers of one shared element type `T`, and every input value has type `T`.
Trailing clobbers are present when the argument count is even. Operands are
numbered outputs first and then inputs in source order, and the expression
yields the first output. `+` read-write outputs receive their initial value from
the pointer and store the updated value back.

Fennec validates the operand structure, basic constraint syntax (no whitespace,
empty alternatives, or missing constraint characters), clobber names
(comma-separated ASCII identifiers), and numeric template references (`%N`
must name a supplied operand; `%%` is a literal percent). Before numeric
template references are checked, C escape sequences in the template are
decoded (so an escaped `%` cannot hide an operand reference) and NUL bytes in
the decoded template are rejected. Constraint strings and clobber lists must
not contain backslash escapes. When a target is known through
`fennec check --target <name>` or `fennec cross --target <name>`, each
constraint alternative is also restricted to a documented subset:

- generic constraints for both targets: `r`, `m`, `o`, `g`, `X`, `i`, `n`, `s`,
  `p`, and matching constraint digits for supplied operands;
- `cortex-m3`: generic plus `l`, `h`, `b`, `k`, `I`, `J`, `K`, `L`, `M`, `G`, `j`;
- `riscv32`: generic plus `I`, `J`, `K`, `L`, `A`, `R`, `S`, `Q`.

Without a target only the basic structural checks apply. Constraint
modifiers, template instruction syntax, memory effects and required clobbers
remain the caller's and toolchain's responsibility; Fennec never infers
clobbers or validates clobber register names.

`atomic_fence()` uses `__atomic_thread_fence(__ATOMIC_SEQ_CST)`; whether that
lowers to a hardware barrier instruction depends on the target and compiler.
An `asm` clobber named `"memory"` is a compiler barrier only and does not emit
a hardware fence by itself.

#### Architecture-specific wrappers and external `.S`

Low-level helpers live in target-specific modules rather than a portable
`std.arch`:

```fennec
import lib.arch_arm

func main() |>
    arm_disable_interrupts()
    arm_nop()
    arm_enable_interrupts()
<|
```

`lib/arch_arm.fncx` provides `arm_nop`, `arm_wfi`,
`arm_enable_interrupts` and `arm_disable_interrupts` for Cortex-M (Thumb-2).
`lib/arch_rv32.fncx` provides `rv_nop`, `rv_wfi` and `rv_fence` for RV32I. They
wrap one `asm` inside `unsafe`; importing the wrong architecture fails at the
assembler. There is no compiler `cfg` or automatic target selection, and these
modules are not meant for hosted x86 or as portable APIs.

For startup code, context switching and other larger assembly routines, keep
the implementation in an external `.S` file and declare it with
`extern "C"`:

```fennec
extern "C" func asm_add(i32 a, i32 b) -> i32;
```

`fennec --freestanding app.fnc build/app.c` emits C only; link that C with the
target startup/support files and the `.S` file using the target toolchain.
`tests/asm_external/` does this for Cortex-M3 and RV32 and checks the result in
QEMU. `tests/arch_arm/` and `tests/arch_rv32/` execute the non-blocking wrappers
and compile-only-test `wfi`, because executing `wfi` without a wake source hangs.
Direct inline `asm` remains the last resort for small target-specific
sequences; Fennec checks operand shape and basic syntax but never infers
constraints or clobbers.

Function attributes are placed before `func`:

```fennec
section(".isr_vectors") interrupt func uart_isr() |>
    ...
<|

func fatal() -> noreturn |>
    ...
<|
```

`section("name")` places the generated function in that linker section;
`interrupt` adds the compiler's interrupt attribute on ARM/RISC-V targets (it is
a no-op on hosted x86). Both are rejected on `main` and `extern` functions.

`arena { ... }` records the allocation-arena mark on entry and releases all
allocations made in the block when it exits, including early `return` paths:

```fennec
arena |>
    let line: string = "temporary" + " value"
    print("%s\n", line)
<|
```

The compiler rejects returning or assigning an `arena`-allocated string from a
scope where its allocation would already be released, and rejects returning or
assigning a slice whose backing storage is a local array. Passing a locally
backed slice to an `extern` function is also rejected. These checks cover
ordinary safe values; pointers obtained through `unsafe` are still the
programmer's responsibility.

### Function pointers

`fn(T1, T2) -> R` is a function-pointer type (`fn() -> R` takes no arguments,
and with no `->` the return type is `void`). A function name used as a value
produces a pointer to it; the pointer is called like a function:

```fennec
func add(i32 a, i32 b) -> i32 |> return a + b <|

func apply(fn(i32, i32) -> i32 f, i32 a, i32 b) -> i32 |>
    return f(a, b)
<|

func main() |>
    let op: fn(i32, i32) -> i32 = add
    let r: i32 = apply(op, 2, 3)
    print("%d\n", r)
<|
```

Signatures must match exactly to assign or pass a function; variadic externs
cannot be taken by address. Function-pointer types are emitted as `typedef`s
in the generated C.

### Standard library

`lib/str.fnc` provides `Buffer` (a growable byte buffer) with `buf_new`,
`buf_reserve`, `buf_push`, `buf_push_str`, `buf_at`, `buf_cstr` and `buf_free`,
built on `malloc`/`realloc` through `extern "C"`. Import it with `import lib.str`.

`lib/map.fnc` provides `Map` (an open-addressing hash map from `string` to
`i64`) with `map_new`, `map_set`, `map_get`, `map_has` and `map_free`;
keys are stored by reference and must outlive the map. Import it with `import lib.map`.

`lib/hex.fncx` is a module-only helper module (`import lib.hex`) with
`hex_nibble(u8) -> i64` (digit value, or `-1`), `hex_digit(i64) -> string`
(one lowercase digit), `hex_byte(u8) -> string` (two digits) and
`hex_value(string) -> i64` (parse a hex number, or `-1` on a bad digit).

`lib/bytes.fncx` is an allocation-free byte-slice helper module
(`import lib.bytes`) for kernel and freestanding code. It provides
`bytes_equal`, `bytes_compare`, `bytes_find(haystack, needle, from)`,
`bytes_fill`, `bytes_copy` and checked big/little-endian
`bytes_u16_be/le`, `bytes_u32_be/le`, `bytes_put_u16_be/le` and
`bytes_put_u32_be/le`. Short reads use `BytesError.TooShort`; small outputs use
`BytesError.NoSpace`.

`lib/ring.fnc` is an allocation-free fixed-capacity 256-byte ring buffer
(`ByteRing`) with `ring_new`, `ring_len`, `ring_free`, `ring_clear`,
`ring_push`, `ring_pop` and `ring_peek`; it is suitable for kernel and
freestanding builds.

`lib/vec.fnc` provides `I64Vec` (`vec_push`, `vec_get`, `vec_set`, `vec_pop`,
`vec_clear`, `vec_free`); `lib/string.fnc` provides growable `String`
(`string_from`, `string_push`, `string_push_str`, `string_cstr`, ...);
`lib/path.fnc` provides `path_basename`, `path_dirname`, `path_extension` and
`path_join`; `lib/io.fnc` wraps text file helpers (`io_read`, `io_write`,
`io_exists`, `io_append`). Modules that allocate (`str`, `map`, `vec`,
`string`, `path`) use `extern "C"` allocation and are not kernel-profile
components themselves.

### Built-in functions

`len(x)`, `abs(x)`, `rand()` and the math functions `sqrt`, `sin`, `cos`, `tan`,
`asin`, `acos`, `atan`, `atan2`, `exp`, `log`, `log10`, `pow`, `fabs`, `floor`,
`ceil`, `fmod` are built in. Link with `-lm` when using the math functions.

Byte/string helpers: `ord(s)` (first byte as int), `chr(n)` (one-byte string),
`hex(s)` / `unhex(s)` (hex encode/decode) and `b64(s)` / `unb64(s)`
(base64 encode/decode). Allocating results come from the arena.

File and process helpers: `read_file(path)` returns the file contents as a
string (empty on failure), `write_file(path, data)` returns `true` on success,
`read_bytes(path)` returns the raw file contents as a `slice<u8>` (length 0 on
failure; the bytes may contain NUL), `write_bytes(path, data)` accepts a
`slice<u8>` or `array<u8, N>` and returns `true` on success, and
`arg_count()` / `arg(i)` expose the command-line arguments (`arg(0)` is the
program name).

Run-time checks abort with `fennec: ... at line N` on an out-of-bounds index
(array, slice or string), division or modulo by zero, `INT_MIN / -1`, signed
integer overflow in `+`/`-`/`*`/unary `-`, an invalid shift count, or a null
dereference.

## Developer tools

`tools/fennec_tools.py` is a dependency-free helper for source trees and CI:

```bash
python tools/fennec_tools.py lint --max-line 120 lib tests/cases
python tools/fennec_tools.py stats --per-file lib
python tools/fennec_tools.py ffi-gate lib
python tools/fennec_tools.py c-quality examples/modbus_gateway/gateway.fncx
```

`lint` checks trailing whitespace, tabs, final newlines, line length and
non-ASCII text; `stats` reports Fennec source size and declarations (with
`--json` for automation); `ffi-gate` runs `fennec ffi --strict` over files and
fails if risky `extern`/export declarations are reported. `c-quality` generates
kernel-profile libraries twice, compares the C/header bytes for determinism,
validates generated `#line` mappings, compiles the generated C and a header
probe with strict warnings, and compiles the generated C with ASan/UBSan unless
`--no-sanitize` is passed. Use `--fennec`, `--cc` and `--keep` to select the
compiler, C compiler and output directory. `c-quality` is a host-side quality
gate, not target execution or a formal proof.

For review and integration guidance, see `SCOPE.md` and `SAFETY.md`.

## How it works

```
source .fnc
  |  fennec_lexer.c      tokens with line/column
  v
 tokens
  |  fennec_parser.c     recursive-descent parser
  v
 AST
  |  fennec_codegen.c    type checking + C emission
  v
 C source  --gcc-->  native binary
```

Type checking is a separate pass (`fennec_semantic.c`); the code generator only
emits C from the already-checked AST.

## Project layout

| File | Role |
| --- | --- |
| `fennec.h` | Tokens, AST and shared declarations |
| `fennec_lexer.c` | Lexer (numbers, strings, comments, operators) |
| `fennec_parser.c` | Parser producing the AST |
| `fennec_semantic.c` | Type checker: scopes, types, assignability, reserved names |
| `fennec_codegen.c` | C code generator (from the checked AST) |
| `fennec_compiler.c` | Command-line driver, module loading, multi-file merge, `build`/`check`/`run`/`test`/`lib`/`cross` |
| `fennec_spec.md` | Language specification (Core 1.0, frozen) |
| `SAFETY.md` | Safety guarantees, trust boundaries and C audit guide |
| `SCOPE.md` | Concise scope, out-of-scope limits, trust boundaries and review checklist |
| `tools/` | Dependency-free developer CLI (`lint`, `stats`, `ffi-gate`, `c-quality`) with Python unit tests |
| `editors/vscode/` | VS Code syntax highlighting, language configuration and snippets |
| `selfhost/lexer.fnc` | Fennec-written lexer (start of the self-hosted compiler) |
| `selfhost/parser.fnc` | Fennec-written recursive-descent parser reporting token/statement counters and first error line |
| `lib/` | Fennec standard-library modules (`str.fnc`, `map.fnc`, `vec.fnc`, `string.fnc`, `path.fnc`, `io.fnc`, `ring.fnc`, `bytes.fncx`, `hex.fncx`, `crc.fncx`, `sha512.fncx`, `ed25519.fncx`, `arch_arm.fncx`, `arch_rv32.fncx`, ...) and the reference `modbus.fncx` / `modbus_ascii.fncx` / `ota.fncx` / `ota_ed25519.fncx` / `framing.fncx` / `modbus_stream.fncx` / `isotp.fncx` components |
| `examples/industrial_bridge/` | Kernel-profile SLIP/RTU <-> Modbus TCP gateway component |
| `examples/modbus_gateway/` | Kernel-profile single-slave RS-485 Modbus RTU <-> Modbus TCP gateway state machine |
| `examples/ota_updater/` | Kernel-profile streaming FOTA upload with incremental CRC-32, framing integration, policy checks, A/B staging and central boot decision helper |
| `examples/cortex_m_app/` | External Cortex-M3 QEMU project with its own BSP, startup, linker and generated kernel libraries |
| `examples/cortex_m_ota/` | External Cortex-M3 QEMU secure-OTA project: signed policy over ISO-TP/COBS/SLIP, OtaAB/OtaBoot power-loss cuts and rollback |
| `examples/cortex_m_cmake/` | CMake Cortex-M3 QEMU project generating gateway/updater kernel libraries and exercising Modbus/OTA UART traffic with a simulated peer |
| `test.fnc`, `examples/` | Sample programs |
| `targets/` | Bare-metal startup, linker scripts and UART/exit support per target |
| `tests/cases/` | Golden tests (compile + run + compare output) |
| `tests/lib/` | Static-library component + C host link test |
| `tests/minimal/` | Allocation-free freestanding library checks and C hosts |
| `tests/modbus/` | Deterministic Modbus RTU/TCP fuzz harness |
| `tests/modbus_ascii/` | ASCII Modbus C host and deterministic fuzz harness |
| `tests/crc/` | CRC-8/16/32 C host vector and incremental-update checks |
| `tests/runtime_safety/` | Malformed C-supplied slice runtime-check host using a panic hook |
| `tests/ota/` | Deterministic OTA/config TLV fuzz harness |
| `tests/framing/` | COBS/SLIP fuzz harness and C host |
| `tests/modbus_stream/` | Modbus TCP stream reassembly fuzz harness and C host |
| `tests/isotp/` | ISO-TP classic-CAN and CAN FD transport C host and deterministic fuzz harnesses |
| `tests/industrial_bridge/` | C host for the industrial bridge example |
| `tests/modbus_gateway/` | C host simulation and deterministic fuzz harness for the RS-485 Modbus RTU/TCP gateway case |
| `tests/modbus_gateway_interop/` | Real `libmodbus` TCP client loopback interoperability check against the gateway library |
| `tests/ota_auth/` | HMAC-SHA256 signed OTA policy host checks |
| `tests/ed25519/` | SHA-512 and RFC 8032 Ed25519 verification C host checks |
| `tests/ota_ed25519/` | Ed25519-signed OTA policy C host checks |
| `tests/ota_updater/` | C host and deterministic fuzz harness for the streaming OTA updater |
| `tests/ota_installer/` | Integrated dual-bank flash, boot-selection, rollback and NOR power-loss journal simulations for OTA |
| `tests/ota_isotp/` | End-to-end OTA over ISO-TP host combining classic CAN/COBS and CAN FD/SLIP links with flow control, framing, policy and A/B staging |
| `tests/arch_arm/`, `tests/arch_rv32/` | Architecture wrapper compile and QEMU tests (WFI is compile-only) |
| `tests/asm_external/` | `extern "C"` plus external `.S` link and QEMU tests for Cortex-M3 and RV32 |
| `tests/targets/` | Bare-metal cross-compile + QEMU test program and target-aware `lib`/`build` validation fixtures |
| `tests/kernel/` | Kernel-profile library + C host tests (Modbus, Modbus ASCII, OTA, framing, ISO-TP, CRC, bytes, atomics) |
| `tests/kernel_negative/` | Features rejected by `fennec lib --kernel` |
| `tests/negative/` | Programs that must be rejected (or abort at run time), including destructuring pattern errors |
| `tests/compile_ok/` | Compile-only positive extern and provenance checks |
| `tests/bytes/` | Allocation-free byte-slice module C host and expected output |
| `tests/compiler_fuzz/` | Deterministic compiler fuzz harness and generated-program property checks |

## Status

Fennec is an early but usable language. Implemented and tested:

- sized numeric types (`i8`..`u64`, `f32`/`f64`, `bool`), `string`
- functions, `if`/`while`/`for`, recursion
- `for x in array|slice`, and `if let` / `while let` on `Result` with nested
  struct/array payload patterns
- struct and array destructuring in `let`, `if let`, `while let` and
  `Ok(...)`/`Err(...)` match arms, with renaming, `_` wildcards, nested
  patterns, duplicate/type/length checks and provenance pruning for scalar
  fields/elements that cannot carry slice or arena provenance
- fixed-size arrays with run-time bounds checks, and `slice<T>` views
- structs (dependency-ordered), enums, and exhaustive `match` with guards
- slice/string lifetime checks that reject returning or storing local slices
  and values allocated in a finished `arena` scope, and reject passing locally
  backed slices to `extern` functions
- `fennec ffi` inventory with `--strict` mode for reviewing C ABI boundaries
- `defer` for cleanup on every exit path
- `Result<T, E>` with `Ok`, `Err`, `?`, `.ok`/`.val`/`.err`, and `Ok(v)`/`Err(e)`
  match patterns
- hex/base64/ord/chr helpers and an arena allocator with scope-based
  reclamation (`arena { ... }`) in addition to exit cleanup
- scoped arena blocks, `volatile`, `noreturn` return types and the raw
  `asm`/atomic builtins inside `unsafe`
- function attributes `section("name")` and `interrupt` for bare-metal
  vector tables and ISR placement
- kernel-profile libraries (`fennec lib --kernel`) with no runtime services,
  no libc fallback, and a weak `fennec_kernel_panic` hook
- `fennec check` for parse/type-check-only editor and CI workflows, plus a
  VS Code grammar/snippet extension in `editors/vscode/`
- allocation-free `lib/ring.fnc`, `lib/bytes.fncx` and additional standard
  modules (`vec`, `string`, `path`, `io`) alongside `str`, `map` and `hex`
- target-aware inline-asm validation for `fennec check --target`,
  `fennec lib --target`, `fennec build --target` and the `target` key in
  `fennec.toml`, sharing the same `cortex-m3`/`riscv32` constraint profiles as
  `fennec cross`
- multiple source files via `-o` or `fennec.toml` (`fennec build`)
- recursive module imports (`import lib.util`, `import "lib/util"`), with
  module-only `.fncx` files preferred over `.fnc` and forbidden from defining
  `main`
- C interop with `extern "C" func ...`, including variadic externs
- safe references `ref<T>` / `refmut<T>` with lexical borrow checking,
  disjoint-field loans, temporary borrows and non-escaping restrictions
- raw pointers `ptr<T>` with mandatory `unsafe`, `null`, pointer arithmetic,
  pointer indexing and pointer casts
- `sizeof`/`offsetof`, packed structs and `volatile`
- read-only, bounds-checked string indexing (`s[i]` returns `u8`) and the
  raw `as string` cast from a pointer inside `unsafe`
- standard library modules `lib/str.fnc` (`Buffer`), `lib/map.fnc` (`Map`) and
  `lib/hex.fncx` (module-only hex helpers)
- bitwise operators and explicit `as` casts
- `switch` on integers/enums with constant `case` values and an optional `else`, plus `break`/`continue`
- top-level `const NAME: Type = expr;` constants (constant expressions only)
- top-level `global NAME: Type = expr;` mutable globals (constant initialisers)
- compile-time checking of `print()` and literal-format `printf()` formats against their arguments
- struct literals must initialise every field
- checked division, shifts, signed overflow (`+`/`-`/`*`/unary `-`) and null dereferences instead of C undefined behaviour
- file helpers (`read_file`, `write_file`, binary `read_bytes`, `write_bytes`) and command-line arguments
- static library builds for C: `fennec lib` emits `libfoo.c`, `libfoo.h` and
  `libfoo.a`, with `fn_<name>` exports, `extern "C"` callbacks and an optional
  `fennec_set_panic_hook`
- selective minimal runtime for `--freestanding` and library builds: only
  referenced includes, types and helpers are emitted; allocation-free components
  have no libc or allocation fallback, and minimal libraries never emit an entry
  point or pull in `main`
- bare-metal cross-compilation: `fennec cross --target cortex-m3|riscv32`
  builds a freestanding ELF with target startup, UART console and QEMU exit
- reference Modbus RTU/TCP component `lib/modbus.fncx`: allocation-free parse,
  build and RTU<->TCP conversion, fuzzed deterministically through its C API
- Modbus ASCII framing component `lib/modbus_ascii.fncx` with strict hex/LRC
  validation, C host and deterministic fuzz coverage
- allocation-free CRC helper module `lib/crc.fncx` (CRC-8/SMBUS,
  CRC-16/CCITT-FALSE and CRC-32/ISO-HDLC) with known-vector host tests
- `asm` operand forms with up to two outputs and four inputs, read-write `+`
  outputs, optional clobbers, C-escape-aware template and constraint
  validation, and bounded `cortex-m3`/`riscv32` constraint profiles for
  `fennec check --target` and `fennec cross`
- reference OTA/config TLV component `lib/ota.fncx`: allocation-free manifest
  and TLV parse/validate/find/build with CRC-32, plus a deterministic fuzzer
- reference COBS/SLIP framing component `lib/framing.fncx` and Modbus TCP
  stream reassembler `lib/modbus_stream.fncx`, both allocation-free and fuzzed
- classic-CAN and CAN FD ISO-TP transport component `lib/isotp.fncx` with
  segmented TX, flow control, RX reassembly, sequence validation, STmin
  decoding, a receiver-side `IsotpFcTx` flow-control helper and deterministic
  reference-model fuzzers
- industrial bridge example combining the components in a kernel-profile
  library called from a C host (`examples/industrial_bridge/`)
- industrial RS-485 Modbus RTU/TCP gateway case (`examples/modbus_gateway/`)
  with register-window protection, unit mapping, response validation, retries,
  timeout exceptions and noise recovery
- streaming OTA/FOTA upload state machine (`examples/ota_updater/`) with
  incremental CRC-32, strict header payload limits, COBS/SLIP streaming
  integration, TLV policy/anti-rollback checks, an A/B trial/confirm
  state machine with persistent metadata records and a central
  `ota_boot_decide` boot/rollback helper
- integrated OTA installer host simulations (`tests/ota_installer/`) with
  dual-bank flash, persistent metadata before erase/boot, NOR journal
  power-loss cuts at every programmed byte, trial boot failure and rollback
  scenarios
- end-to-end OTA over ISO-TP integration host (`tests/ota_isotp/`) linking
  classic-CAN/COBS and CAN FD/SLIP transport, flow control, framing, policy
  validation and A/B staging in one C translation unit
- Fennec-written recursive-descent parser (`selfhost/parser.fnc`) covering
  Core 1.0 declarations, statements, types and expressions with error-line
  reporting; malformed C-supplied slices are exercised at the runtime boundary
  in `tests/runtime_safety/`
- architecture-specific wrappers (`lib/arch_arm.fncx`, `lib/arch_rv32.fncx`)
  and external `.S` routines called through `extern "C"`, tested on Cortex-M3
  and RV32 QEMU targets
- external Cortex-M3 integration project (`examples/cortex_m_app/`) with its
  own BSP, startup and linker, built against generated gateway/updater kernel
  libraries and executed under QEMU
- external Cortex-M3 secure-OTA project (`examples/cortex_m_ota/`) generating
  one kernel library for Ed25519-signed policy verification over classic CAN
  COBS and CAN FD SLIP ISO-TP, OtaAB staging, trial/confirm/rollback boot
  decisions and byte-level power-loss cuts under QEMU
- CMake Cortex-M3 integration project (`examples/cortex_m_cmake/`) generating
  gateway and updater kernel libraries, linking them with an external BSP and
  running Modbus/OTA UART traffic with a simulated peer under QEMU
- deterministic compiler fuzz/property harness (`tests/compiler_fuzz/`) driving
  lexer, parser and semantic checks over generated and mutated programs, with
  ASan/UBSan runs in Linux CI
- generated-C quality gate (`tools/fennec_tools.py c-quality`) checking
  deterministic kernel C/header output, `#line` mappings, strict host
  compilation and ASan/UBSan compilation
- diagnostics include a source excerpt and caret in addition to
  `file:line:col: error: message`
- a unified driver: `fennec run`, `fennec check`, `fennec test`, `fennec build`,
  `fennec lib`, `fennec cross`

Test suites: `tests/run.ps1` (golden outputs, the static-library link test,
deterministic component fuzz tests, bare-metal QEMU targets when the cross
tools are installed, 6 minimal freestanding library tests, 10 kernel-profile
library tests, architecture wrapper and external `.S` QEMU tests, the external
`cortex_m_app`, `cortex_m_ota` and CMake `cortex_m_cmake` QEMU projects, 17
generated-C quality checks, 5 target-aware inline-asm validation checks, 8
target-aware `lib`/`build` validation checks, the deterministic compiler
fuzz/property checks, and the industrial bridge, Modbus gateway, Modbus ASCII,
OTA updater, ISO-TP, OTA installer and OTA-over-ISO-TP tests) and
`tests/negative.ps1` (rejected programs, destructuring and run-time checks,
kernel-profile rejections and the diagnostic excerpt check), or `fennec test`.
Current baseline: 142 positive checks, 132 negative checks and 10 Python tool
tests passing. CI also builds and tests with Clang on Linux, runs the compiler
and component fuzz harnesses under ASan/UBSan, and runs the external Cortex-M3
projects through their `Makefile`/CMake builds on Linux.

Still planned:

- a richer standard library (`String`, dynamic arrays and collections beyond
  the current fixed `Buffer`/`Map`/`I64Vec`/`String` modules)
- broader target-specific `asm` constraint profiles and operand shapes beyond
  two outputs and four inputs (basic operand, constraint and clobber syntax is
  validated, and `cortex-m3`/`riscv32` have bounded target checks)
- a self-hosted compiler: `selfhost/lexer.fnc` (tokens with positions,
  comments, literals, operators) and `selfhost/parser.fnc` (recursive-descent
  parser with error-line reporting) are in place; next come the semantic pass
  and code generator, then bootstrap with the C compiler and a fixed-point
  self-build check

The language is frozen as "Core Fennec 1.0" (see `fennec_spec.md`) so the
self-hosted compiler has a fixed target instead of a moving one.
