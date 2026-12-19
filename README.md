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
| Manual `malloc`/`free` bookkeeping | String results are allocated in a small arena freed automatically at exit |
| Name clashes with the C library | User functions are emitted as `fn_<name>` |
| Cryptic errors | Every error is `file:line:col: error: ...` |
| Braces and boilerplate | Blocks use `|>` … `<|`, semicolons are optional |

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
```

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
import mathx            // mathx.fnc next to this file
import "lib/util"       // lib/util.fnc
import "lib/util.fnc"   // same file, written out
```

Dotted names map to directories (`import lib.util` reads `lib/util.fnc`).
Imports resolve relative to the importing file first, then the working
directory.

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

### Raw pointers and unsafe

`ptr<T>` is a real C pointer. The address-of `&`, dereference `*`, indexing a
pointer, pointer arithmetic and casts involving pointers are raw operations and
must be inside `unsafe |> ... <|`:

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

## How it works

```
source .fnc
   │  fennec_lexer.c      tokens with line/column
   ▼
 tokens
   │  fennec_parser.c     recursive-descent parser
   ▼
 AST
   │  fennec_codegen.c    type checking + C emission
   ▼
 C source  ──gcc──►  native binary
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
| `fennec_compiler.c` | Command-line driver, module loading, multi-file merge, `build`/`run`/`test` |
| `fennec_spec.md` | Language specification (Core 1.0, frozen) |
| `selfhost/lexer.fnc` | Fennec-written lexer (start of the self-hosted compiler) |
| `lib/` | Fennec standard-library modules (`str.fnc`, `map.fnc`) |
| `test.fnc`, `examples/` | Sample programs |
| `tests/cases/` | Golden tests (compile + run + compare output) |
| `tests/negative/` | Programs that must be rejected (or abort at run time) |

## Status

Fennec is an early but usable language. Implemented and tested:

- sized numeric types (`i8`..`u64`, `f32`/`f64`, `bool`), `string`
- functions, `if`/`while`/`for`, recursion
- `for x in array|slice`, and `if let` / `while let` on `Result`
- fixed-size arrays with run-time bounds checks, and `slice<T>` views
- structs (dependency-ordered), enums, and `match` with guards
- `defer` for cleanup on every exit path
- `Result<T, E>` with `Ok`, `Err`, `?`, `.ok`/`.val`/`.err`, and `Ok(v)`/`Err(e)`
  match patterns
- hex/base64/ord/chr helpers and an arena allocator
- multiple source files via `-o` or `fennec.toml` (`fennec build`)
- recursive module imports (`import lib.util`, `import "lib/util"`)
- C interop with `extern "C" func ...`, including variadic externs
- raw pointers `ptr<T>` with mandatory `unsafe`, `null`, pointer arithmetic,
  pointer indexing and pointer casts
- `sizeof`/`offsetof`, packed structs and `volatile`
- read-only, bounds-checked string indexing (`s[i]` returns `u8`) and the 
  raw `as string` cast from a pointer inside `unsafe`
- standard library modules `lib/str.fnc` (`Buffer`) and `lib/map.fnc` (`Map`)
- bitwise operators and explicit `as` casts
- `switch` on integers/enums with constant `case` values and an optional `else`, plus `break`/`continue`
- top-level `const NAME: Type = expr;` constants (constant expressions only)
- top-level `global NAME: Type = expr;` mutable globals (constant initialisers)
- compile-time checking of `print()` and literal-format `printf()` formats against their arguments
- struct literals must initialise every field
- checked division, shifts, signed overflow (`+`/`-`/`*`/unary `-`) and null dereferences instead of C undefined behaviour
- file helpers (`read_file`, `write_file`, binary `read_bytes`, `write_bytes`) and command-line arguments
- a unified driver: `fennec run`, `fennec test`, `fennec build`

Test suites: `tests/run.ps1` (32 golden outputs) and `tests/negative.ps1`
(24 rejections + 8 run-time checks), or `fennec test`.

Still planned:

- `Result<T, E>` with struct/array payloads (currently scalar/slice/enum only)
- richer patterns (struct/array destructuring, nested patterns)
- scope-based arena reclamation (today the arena is released at exit)
- a richer standard library (`String`, dynamic arrays) on top of `Buffer`
- a self-hosted compiler: the Fennec-written lexer lives in
  `selfhost/lexer.fnc` (tokens with positions, comments, literals, operators);
  next come parser, semantic pass and code generator, then bootstrap with the
  C compiler and a fixed-point self-build check

The language is frozen as "Core Fennec 1.0" (see `fennec_spec.md`) so the
self-hosted compiler has a fixed target instead of a moving one.
