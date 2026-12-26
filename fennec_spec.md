# Fennec Language Specification - Core 1.0

Fennec is a statically typed language with C semantics that compiles to C.
This document describes Core Fennec 1.0 as implemented by the reference
compiler in this repository. Core 1.0 is the frozen target for the
self-hosted compiler: features beyond it are additive and listed as planned
in the README.

## 1. Lexical structure

### 1.1 Comments

```
// line comment
/* block comment (does not nest) */
```

### 1.2 Identifiers

`[A-Za-z_][A-Za-z0-9_]*`

### 1.3 Keywords

```
func let if else while for in return import print true false
struct enum match switch case defer break continue const
extern ptr fn global unsafe packed sizeof offsetof volatile null as arena
```

`section`, `interrupt` and `noreturn` are contextual names used in function
attributes and return types; they are not general expression identifiers.

### 1.4 Literals

- Integer: `42`, `0`, `0xFF`
- Floating point: `2.5`, `1e9`, `3.0e-4`
- String: `"text"` with C-style escapes (`\n`, `\t`, `\"`, `\\`). The escapes
  are preserved verbatim in the generated C.

A single `.` is a decimal point only when it is not followed by another `.`
(so `0..5` is the range `0` to `5`).

### 1.5 Operators and punctuation

```
( ) [ ] { } , ; : . .. ... ? -> => |>  <|
+ - * / % & | ^ << >> ~
= == != < <= > >= && ||
! & *
```

Note that `&` and `*` are both prefix (address-of, dereference) and infix
(bitwise and, multiplication) depending on position.

### 1.6 Semicolons and line breaks

A `;` may terminate a `let`, expression, `print` or `return` statement. It is
optional. Statements are line-oriented: an operator that begins a new line does
not continue the previous expression, so

```
let p: ptr<i32> = &x
*p = 1
```

is two statements. Put a binary operator at the end of the line when an
expression spans lines.

## 2. Blocks

A block begins with `{` and ends with `}`. The classic `|>` and `<|` tokens are
kept as a compatibility alias; either delimiter may open or close any block.
Blocks are used for function bodies, `if` / `else` branches, loop bodies,
`match` arms, `switch` cases and `unsafe` sections. Blocks may be nested.

A struct literal is only recognised when an identifier is immediately followed
by `{` whose next two tokens are `IDENT ':'`; this keeps `match c {` and
`while flag {` unambiguous.

## 3. Types

Scalar types are fixed-width and map to `<stdint.h>`:

| Fennec type | C type | Notes |
| --- | --- | --- |
| `i8` `i16` `i32` `i64` | `intN_t` | signed; `int` = `i32`, `long` = `i64` |
| `u8` `u16` `u32` `u64` | `uintN_t` | unsigned |
| `f32` `f64` | `float` / `double` | `double` = `f64`, `float` = `f32` |
| `bool` | `bool` | `true` / `false` |
| `string` | `const char *` | immutable, first class |
| `void` | `void` | return type only |
| `ptr<T>` | `T *` | raw pointer; raw operations need `unsafe` |
| `ref<T>` | `T *` | shared reference; lexically borrow-checked |
| `refmut<T>` | `T *` | exclusive mutable reference; lexically borrow-checked |

`volatile T` adds the C `volatile` qualifier to a scalar, pointer target or
struct. A `ptr<T>` whose `T` is a struct is emitted as `struct F_T *`, so a
struct may point to itself.

Composite types:

| Type | Meaning |
| --- | --- |
| `array<T, N>` | fixed-size array of `N` elements (N > 0), bounds-checked |
| `slice<T>` | checked view over an array or another slice |
| `struct Name |> field: T, ... <|` | named record |
| `struct packed Name |> ... <|` | record with `__attribute__((packed))` (GCC/Clang) |
| `enum Name |> A, B, ... <|` | integer constants `Name.A`, ... |
| `Result<T, E>` | success value `T` or error value `E` |
| `fn(T1, ...) -> R` | function pointer; `-> R` defaults to void |

Literal values must fit their declared integer type. There are no implicit
narrowing conversions; an `int` widens to a float, but a float does not convert
to an int. Mixing a `string` with a number, or using a composite where a scalar
is required, is a compile-time error. Arrays cannot be passed or returned by
value; use `slice<T>`. A `Result` payload may be a number, `bool`, `string`,
`slice`, enum or another `Result` (not a struct, array or function pointer,
for now). A function-pointer parameter or return type cannot be an array or
`void`.

References are local, non-escaping values. A `ref<T>` or `refmut<T>` cannot
be stored in a struct field, array, slice, `Result`, global or constant, or
returned from a function, nor can it appear in an extern declaration, an
exported library signature, a nested reference, `ref<void>`, `ref<array<...>>`
or a function-pointer signature. References may appear in local variables,
local function parameters outside exported/extern APIs, and call arguments.
`refmut<T>` coerces to `ref<T>`.

## 4. Variables

```
let name = expression;
let name: Type = expression;
```

The type is inferred from the initialiser, or written after a colon. An array
literal needs a declared array type. A variable cannot be re-declared in the
same scope, and its name cannot be a C keyword or a reserved runtime name (for
example `printf`, `malloc`, `sqrt`, `Ok`, `Err`).

### 4.1 Top-level constants

```
const MAX: int = 100;
const NAME: string = "fennec";
```

A `const` declaration appears at top level with an explicit type and an
initialiser that must be a constant expression: literals, unary `-`/`~`/`!`
and binary arithmetic, bitwise, comparison or logical operators over constant
expressions, and enum items. The type must be a number, `bool` or `string`.
Constants are read-only, visible everywhere in the program (including imported
modules), and are emitted as `static const` definitions in C. A name already
used by a function, struct or enum is rejected.

### 4.2 Top-level globals

```
global counter: i32 = 0;
global label: string = "idle";
```

`global NAME: Type = expr;` declares a mutable program-wide variable. Like a
constant it needs an explicit scalar type (`int`, `float`, `bool`, `string`)
and a constant-expression initialiser; it is emitted as a `static` C variable
and may be read and assigned anywhere in the program (including imported
modules). Assigning to a `const` is a compile-time error. A global follows the
same naming rules as a constant and shares the same namespace.

### 4.3 Pattern bindings

`let` accepts a binding pattern instead of a single name:

```
let Point { x, y } = p;                    // shorthand fields
let Point { x: px, y: _ } = p;             // rename, discard with _
let Line { a: Point { x, y: _ }, b } = l;  // nested struct pattern
let [lo, hi]: array<int, 2> = pair;        // array pattern + type
let _ = side_effect();                     // evaluate and discard
```

A binding pattern is `_`, an identifier, `StructName { field, field: pattern,
... }`, or `[pattern, ...]`. A struct field without `:` binds the field name;
`field: _` ignores that field. `_` cannot be used as a shorthand field name.
An array pattern must match the array length exactly and requires a type
annotation on the `let`. Nested patterns are allowed in struct fields and array
elements. Fields may be empty (`Point {}`) to ignore every field.

Each bound name receives a copy of the matching field/element value; a bound
slice still carries the slice's tracked provenance, while scalar bindings whose
types cannot carry slices or strings do not inherit unrelated provenance. All
names enter scope at once. Duplicate binding names, duplicate fields, unknown
fields, a struct pattern for a different struct type, an array pattern for a
non-array or wrong length,
and any attempt to bind a reference are compile errors. A pattern binding
copies values and cannot observe later changes to the source aggregate.
Patterns apply to struct and array values only in `let`; they do not imply
enum or literal matching.

The same binding patterns can appear as the `Result` payload in `if let`,
`while let` and `Ok(...)`/`Err(...)` match arms; for example
`if let Ok(Point { x, y: _ }) = next() |> ... <|`.

## 5. Functions

```
func name(type param, ...) -> returntype |>
    statements
<|
```

- Parameters are written `Type name` and require explicit types.
- `returntype` may be omitted: it is then `void` (`int` for `main`).
- `func main() |>`, or `func main() -> int |>`, is the entry point and has no
  parameters; it is emitted as `int main(void)`.
- Functions may be called before their definition.
- A non-`void` function should return a value on every reachable path; a `void`
  function cannot return a value.
- A return type may be `Result<T, E>`; `Ok(x)` / `Err(e)` infer their type from
  the return annotation.

An external function declares a C function and has no body:

```
extern "C" func name(type param, ...) -> returntype
extern "C" func name(type param, ...) -> returntype
```

- `extern` may be followed by the string `"C"` (the only supported convention)
  or by `func` directly.
- The declaration ends at `;` (optional) and emits a prototype using the C name
  unchanged; calls also use that name. Fennec functions are `fn_<name>`.
- An external function cannot be `main`, and its types must match the real C
  prototype.
- A trailing `...` makes it variadic. Only `extern` functions may be variadic,
  and they need at least one fixed parameter: `extern "C" func printf(string
  fmt, ...) -> i32`. Arguments after the fixed parameters are passed through
  unchanged.

### 5.1 Function attributes and noreturn

A function definition may be preceded by `section("name")` and/or `interrupt`:

```
section(".isr_vectors") interrupt func uart_isr() |>
    ...
<|
```

- `section("name")` requires a non-empty string literal. Names containing
  quotes, backslashes or control characters are rejected. The generated C uses
  a `section` attribute (plus `used`) and places the function in that linker
  section.
- `interrupt` emits the toolchain's interrupt attribute on ARM and RISC-V
  targets (`__attribute__((interrupt))`) and no attribute on hosted targets.
  The compiler does not validate the calling convention, register save set or
  vector-table layout for the target; those remain the toolchain/project's
  responsibility.
- Attributes are rejected on `main` and on `extern` function declarations.
- A return type written as `noreturn` emits an `__attribute__((noreturn)) void`
  function and an unreachable path if control reaches the end of the body. It
  is intended for panic/halt helpers and is not a substitute for terminating
  every path with `return` in ordinary functions.

## 6. Statements

### 6.1 Expression statement

```
expression;
```

### 6.2 Assignment

Assignment is an expression. The left-hand side must be a variable.

```
x = x + 1;
```

### 6.3 print

```
print(format_expression, arg, ...);
```

The first argument must be a `string`; it is passed to C `printf`, so it may
contain `%d`, `%f`, `%s`, etc. There must be at least one argument.

When the format is a string literal the compiler checks it: the number of
placeholders must equal the number of extra arguments, `%d`/`%u`/`%x`/`%c`
need a 32-bit-or-smaller integer (or `bool`), `%lld`/`%llu` need a 64-bit
integer, `%f` needs a float, `%s` a string, and `%p` a pointer. `%l` alone is
rejected in favour of `%lld`/`%llu`. The same check is applied to calls of an
`extern` `printf` whose format argument is a string literal.

### 6.4 if / else

```
if condition |>
    ...
<| else if condition |>
    ...
<| else |>
    ...
<|
```

Conditions must be numeric (int or double). A `string` used as a condition is a
compile-time error.

A `Result` can be tested and its payload bound in one step:

```
if let Ok(v) = expression |>
    ...
<| else |>        // else is optional
    ...
<|
```

The value must be a `Result`; `Ok(pattern)` binds the success payload,
`Err(pattern)` binds the error. `_` ignores the payload. The pattern may be a
nested struct or array binding pattern as described in section 4.3. The binding
is scoped to the `if` body.

### 6.5 while

```
while condition |>
    ...
<|
```

`while let` tests and binds a `Result` on every iteration, stopping when the
pattern no longer matches. The payload pattern follows section 4.3 (including
nested struct/array patterns):

```
while let Ok(v) = next() |>
    ...
<|
```

### 6.6 for

```
for variable in start..end |>     // integer range
    ...
<|

for variable in collection |>     // array or slice
    ...
<|
```

In the range form, `variable` is a fresh `int` scoped to the loop; `start` and
`end` must be integers, iterating while `variable < end`. In the collection form,
`collection` must be an `array<T, N>` or `slice<T>`, and `variable` is a fresh
`T` holding each element in order.

### 6.7 return

```
return;            // void functions only
return expression; // non-void functions
```

### 6.8 defer

```
defer statement;
```

Allowed only at the top level of a function body. The statement runs when the
function returns, in reverse order of declaration, on every exit path
(including each `return`).

### 6.9 match

```
match subject |>
    pattern => statement
    pattern if guard => |> statements <|
    _       => statement
<|
```

`subject` must be an integer, enum or `Result`. For integers/enums, patterns are
integer literals, `true` / `false`, `Enum.Item`, or the wildcard `_`. For a
`Result`, patterns are `Ok(pattern)` / `Err(pattern)` (bind the payload), or
`_`. The `pattern` may be a nested struct or array binding pattern as described
in section 4.3, or `_` to ignore the payload. An arm may add `if guard`; the guard is evaluated only when
the pattern matches and may use the bound payload. Multiple guarded `_` arms are
allowed; at most one unguarded `_` is allowed. A `match` must be exhaustive:
it needs an unguarded `_`, both unguarded `Ok` and `Err` arms for a `Result`,
or an unguarded arm for every item of an enum. Guarded arms do not make a
match exhaustive. Without guards, an integer/enum `match` compiles to a C
`switch`; otherwise arms are tested in order.

### 6.10 switch, break and continue

```
switch expr |>
    case 0 |>
        statements
    <|
    case 1 |>
        statements
    <|
    else |>
        statements
    <|
<|
```

The subject must be an integer, enum or bool. Each case value is an integer
literal, a negated integer literal, or an enum item, and must be a constant;
duplicate values and more than one `else` are errors. Each branch runs to its
end automatically (the generated C adds `break`) and branches do not fall
through. `break` exits the innermost loop or `switch`; `continue` skips to
the next iteration of the innermost loop and is only valid inside a loop.

### 6.11 Arrays and slices

```
let a: array<int, 5> = [10, 20, 30, 40, 50];
let b: array<int, 3> = [0; 3];      // three zeros
let s: slice<int> = a[1..4];        // elements 1,2,3
a[0] = 7;                           // checked indexing
```

Array and slice indexing is bounds-checked at run time; out-of-range access
aborts with an "out of bounds" message. `len(x)` gives the length.

A `string` may be indexed in safe code: `s[i]` returns the byte at `i` as `u8`,
is bounds-checked against `strlen(s)` and is read-only (assigning to `s[i]` is
an error).

### 6.12 Structs and field access

```
struct Point |> x: int; y: int <|

let p: Point = Point{ x: 3, y: 4 };
p.x = p.x + 1;
```

A struct literal must name every field exactly once; a missing or duplicate
field is a compile-time error.

If the base of `.` is a `ptr<S>` where `S` is a struct, the field is accessed
through the pointer with an implicit null check; this is a safe operation and
needs no `unsafe` block.

### 6.13 Enums and Result

```
enum Color |> Red, Green, Blue <|
let c: Color = Color.Green;

// Result<T, E> with Ok/Err and early propagation via ?
func divide(int a, int b) -> Result<int, string> |>
    if b == 0 |> return Err("division by zero"); <|
    return Ok(a / b);
<|
```

`?` may only be used inside a function returning a `Result` with the same error
type. Inspect a result with `.ok` (bool), `.val` (T) and `.err` (E). The `?`
operator is lowered to a GCC/Clang statement expression, so generated C that
uses it requires GCC or Clang; other programs remain plain C11.

### 6.14 unsafe

```
unsafe |>
    statements
<|
```

Raw memory operations are only allowed inside `unsafe`: dereferencing `*`,
indexing a `ptr<T>`, pointer arithmetic, assigning through a raw pointer, and
any cast that involves a raw pointer. Safe references use `ref<T>` and
`refmut<T>` (see 6.15); inside `unsafe`, `&place` produces a raw `ptr<T>` and
`&mut place` produces a checked `refmut<T>`. Safe code cannot reach raw memory
operations by accident, and an `unsafe` block is the place to audit.

Related expressions:

- `null` is the null pointer; it needs a pointer annotation
  (`let p: ptr<i32> = null`) and may be compared with `==` / `!=`.
- `sizeof(T)` and `offsetof(T, field)` yield `u64` (format with `%llu` on the
  toolchains this compiler targets). `sizeof` accepts scalars, pointers, structs,
  slices and `Result`; not `void` or an array type.
- `expr as T` is an explicit cast. Numeric-to-numeric casts are allowed in safe
  code; casts involving pointers, from an integer to `ptr<T>`, or `as string`
  from a pointer, require `unsafe`.
- Packed structs and `volatile` change the generated C layout/qualifiers; both
  are compile-time attributes with no run-time cost.

Atomic builtins and `asm` are also raw operations and require `unsafe`:

- `atomic_load(ptr<T>) -> T`
- `atomic_store(ptr<T>, T) -> void`
- `atomic_xchg(ptr<T>, T) -> T` (returns the previous value)
- `atomic_add`, `atomic_sub`, `atomic_or`, `atomic_and`, `atomic_xor`
  (`ptr<T>, T -> T`, returning the previous value; `T` must be an integer)
- `atomic_cas(ptr<T>, T expected, T desired) -> T` (returns the value observed
  at the target; stores `desired` only when it equals `expected`)
- `atomic_fence() -> void`

`T` may be an 8/16/32/64-bit integer, `bool` or a pointer type. Operations
compile to GCC/Clang `__atomic_*` builtins with `__ATOMIC_SEQ_CST`; no
`<stdatomic.h>` types are required. The compiler does not add synchronization
around other runtime state or prove user-level lock-freedom.

`asm` accepts a template string literal and optionally a clobber list and
ordered `(constraint, operand)` pairs:

```
asm("nop")                                                   // void
asm("nop", "cc, memory")                                     // void, clobber list
asm("mov $1, %0", "=r", &out)                                // one output, returns out's value
asm("mov %1, %0", "=r", &out, "r", value)                    // one output, one input
asm("mov %1, %0", "=r", &out, "r", value, "cc")              // with clobbers
asm("mov $2, %0", "=r", &out, "cc")                          // one output and clobbers
asm("mov %2, %0; mov %2, %1", "=r", &a, "=r", &b, "r", value) // two outputs
asm("mov %2, %0; mov %2, %1", "=r", &a, "=r", &b, "r", value, "cc")
asm("mov %1, %0; add %2, %0; add %3, %0",
    "=&r", &out, "r", a, "r", b, "r", c, "cc")               // one output, three inputs
```

Forms are `asm(template)`, `asm(template, clobbers)`, and operand forms
`asm(template, constraint1, operand1, constraint2, operand2, ... [, clobbers])`.
Argument 0 must be a string literal. In operand forms the arguments after the
template are operand pairs and, when the total argument count is even, a final
clobber string literal. Constraints are string literals: an output constraint
starts with `=` or `+`, and an input constraint must not. At least one output
is required, outputs must precede inputs, and there may be at most two outputs
and at most four inputs. Output operands must be non-void raw pointers with the
same element type `T`; every input value must have type `T`. Output-only forms
such as `asm(template, out_constraint, out_ptr [, clobbers])` are accepted.

Operands are numbered outputs first, then inputs, in source order (`%0` is the
first output, `%1` the second output or first input as applicable). The
generated sequence loads the initial output value(s), runs GNU extended asm,
stores the output(s) back through the pointer(s), and yields the first output.
Clobber lists are optional non-empty comma-separated ASCII identifiers such as
`"cc, memory"`.

The compiler validates the operand structure and basic syntax: constraints
must be non-empty without whitespace or control characters, must not contain
empty comma alternatives, must not contain backslash escapes, and must include
a constraint character after optional modifiers (`& % ? ! # *`); clobber lists
must consist of non-empty comma-separated ASCII identifier names and must not
contain backslash escapes; numeric template references `%N` must be less than
the number of supplied operands and a bare trailing `%` is rejected (`%%` is
the literal percent escape). C escape sequences in the template are decoded
before the `%N` check and decoded NUL bytes are rejected.

When a target is known through `fennec check --target <name>` or
`fennec cross --target <name>`, constraint alternatives are limited to a
documented subset: generic `r`, `m`, `o`, `g`, `X`, `i`, `n`, `s`, `p` and
matching operand digits; `cortex-m3` also allows `l`, `h`, `b`, `k`, `I`, `J`,
`K`, `L`, `M`, `G`, `j`; `riscv32` also allows `I`, `J`, `K`, `L`, `A`, `R`,
`S`, `Q`. Without a target only the structural checks apply. Constraint
modifiers, template instruction syntax, memory effects, clobber register names
and required clobbers are still the caller's and toolchain's responsibility
and are not validated by Fennec.

### 6.15 Safe references and borrow checking

Outside `unsafe`, `&place` has type `ref<T>` (shared reference) and
`&mut place` has type `refmut<T>` (exclusive mutable reference). Both bind
lexically to the borrowed place:

```
let x: int = 10
let r: ref<int> = &x          // shared borrow
print("%d\n", *r)
if true |>
    let m: refmut<int> = &mut x
    *m = *m + 1               // mutable borrow ends with this block
<|
```

Borrow rules:

- A place cannot be mutated or mutably borrowed while a shared or mutable
  borrow of it is active.
- A mutable borrow conflicts with all other loans on the same place; a shared
  borrow conflicts with mutable loans and permits other shared borrows.
- Disjoint fields of the same struct may be borrowed independently; a whole
  struct loan overlaps all of its fields.
- A loan lasts until the reference variable's scope ends. Passing `&place` or
  `&mut place` directly as a call argument creates a temporary loan that ends
  after the call; other temporary loans are cleared at expression boundaries.
  A reborrow keeps the underlying loan chain but is released at its own scope.
- Reading a shared reference and reading/writing a mutable reference require
  the referenced place to be mutable or exclusively borrowed as appropriate;
  mutation through a shared reference is rejected.
- References cannot escape (see section 3), cannot be reassigned or copied as
  values, cannot be indexed, formatted, compared or used with pointer or
  atomic operations, and cannot be cast to a pointer.
- `unsafe` does not disable these reference checks for `refmut<T>`.

There is no move/drop semantics or full ownership tracker. Slices, raw pointers
and values returned by `extern` or `unsafe` do not get lifetime analysis; the
programmer remains responsible for their backing storage.

### 6.16 arena scopes

```
arena |>
    let s: string = "temporary" + " value"
    print("%s\n", s)
<|
```

An `arena` block (also accepted with `{ ... }`) records the current arena mark
on entry and releases every compiler-managed allocation made inside the block
when the block exits, including on early `return`. Allocations made before the
block are preserved. Returning or assigning a string allocated inside a
finished or enclosing `arena` block, or a slice backed by local storage, is a
compile-time error; provenance is tracked through bindings, `if let`, `while
let`, `match`, `Result` payloads, loops, field access and indexing, and is
retained only for value types that can carry slices or strings. Passing a
locally backed slice to an `extern` function is also rejected. Raw pointers
obtained through `unsafe` are not tracked. Memory allocated outside any `arena`
block remains until process exit or an enclosing scope cleanup. The allocation
backend must be available: hosted executables use `malloc` by default, while
freestanding builds need `set_allocator`.

### 6.17 Function pointers

```
func add(i32 a, i32 b) -> i32 |> return a + b <|
func apply(fn(i32, i32) -> i32 f, i32 a, i32 b) -> i32 |> return f(a, b) <|

func main() |>
    let op: fn(i32, i32) -> i32 = add
    print("%d\n", apply(op, 2, 3))
<|
```

- `fn(T1, ..., Tn) -> R` is a function-pointer type; the `-> R` part may be
  omitted for a void return.
- A function name used as an expression yields a pointer to that function.
  Variadic externs cannot be taken by address.
- Calling a variable (or parameter) whose type is `fn(...)` is allowed; the
  argument count and types are checked against the signature. Calling a
  variable of any other type is an error.
- Assignment and argument passing between function pointers require identical
  signatures (parameter types and return type).
- In generated C each distinct signature is one `typedef R (*F_Fn_<mangle>)(...);`
  placed before structs and functions; nested fn types are defined first.

## 7. Operators

From lowest to highest precedence:

| Level | Operators | Associativity |
| --- | --- | --- |
| 1 | `=` | right |
| 2 | `\|\|` | left |
| 3 | `&&` | left |
| 4 | `\|` | left |
| 5 | `^` | left |
| 6 | `&` | left |
| 7 | `==` `!=` | left |
| 8 | `<` `<=` `>` `>=` | left |
| 9 | `<<` `>>` | left |
| 10 | `+` `-` | left |
| 11 | `*` `/` `%` | left |
| 12 | unary `!` `-` `+` `~` `&` `*` | right |
| 13 | `as` cast | left |
| 14 | postfix `(`call`)` `[`index`]` `.`field `[lo..hi]` `?` | left |

- `+`, `==`, `!=`, `<`, `<=`, `>`, `>=` are defined on `string` when both
  operands are strings. `+` concatenates; the comparisons compare contents.
- `%`, `&`, `|`, `^`, `<<`, `>>` and unary `~` require integer operands.
- `&` and `*` are addresses/dereference in prefix position and bitwise-and /
  multiplication in infix position.
- Pointer `==` / `!=` compare addresses; `ptr<T> + int` and `ptr<T> - int`
  require `unsafe` and are not allowed on `ptr<void>`. Pointer subtraction
  between two pointers is not supported.
- Arithmetic yields a float if either operand is a float, otherwise the wider
  of the two integer types. Integer `/` truncates.
- Comparisons and logical operators yield `bool`.
- `?` on a `Result<T, E>` yields `T` or returns `Err` early from the enclosing
  `Result`-returning function.

## 8. Imports

```
import header_name
import "header_name"
import module
import "path/to/module"
```

An import whose text ends in `.h` is a C header and emits
`#include <header_name>`. The standard headers `stdio.h`, `stdlib.h`,
`string.h` and `math.h` are always included; use `import` only for others.

Every other import names a Fennec module and emits no `#include`. The compiler
loads the module recursively, before the importing file, and loads each file
only once:

- A dotted name maps to directories: `import lib.util` looks for
  `lib/util.fncx` first, then `lib/util.fnc`.
- A path is used as written; an extension is appended when missing, trying
  `.fncx` before `.fnc`.
- Resolution is relative to the importing file first, then the working
  directory.
- Module imports may appear anywhere a top-level import is allowed; their
  functions, structs and enums become part of the program.

A `.fncx` file is a module-only Fennec source file. It is compiled and merged
like a `.fnc` module, but it must not define `main`; a compiler that loads a
`.fncx` file containing `main` (as an import or as a top-level input) rejects
the program.

A file reached both as a top-level input and as a module is still compiled
once.

## 9. Built-in functions

| Function | Signature | Result |
| --- | --- | --- |
| `len` | `len(string)`, `len(array)`, `len(slice)` | `int` |
| `abs` | `abs(number)` | `int` |
| `rand` | `rand()` | `int` |
| `ord` | `ord(string)` | `int` (first byte) |
| `chr` | `chr(int)` | `string` (one byte) |
| `hex` / `unhex` | `hex(string)` / `unhex(string)` | `string` |
| `b64` / `unb64` | `b64(string)` / `unb64(string)` | `string` |
| `read_file` | `read_file(path)` | `string` (empty on failure) |
| `write_file` | `write_file(path, data)` | `bool` |
| `read_bytes` | `read_bytes(path)` | `slice<u8>` (empty on failure; may contain NUL) |
| `write_bytes` | `write_bytes(path, slice<u8> or array<u8, N>)` | `bool` |
| `arg_count` | `arg_count()` | `int` (includes the program name) |
| `arg` | `arg(int)` | `string` (empty when out of range) |
| `Ok` / `Err` | `Ok(value)` / `Err(error)` | `Result<T, E>` (contextual) |
| unary math | `sqrt`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `exp`, `log`, `log10`, `floor`, `ceil`, `fabs` | `f64` |
| binary math | `pow`, `atan2`, `fmod` | `f64` |
| atomics | `atomic_load`, `atomic_store`, `atomic_xchg`, `atomic_add`, `atomic_sub`, `atomic_or`, `atomic_and`, `atomic_xor`, `atomic_cas`, `atomic_fence` | see 6.14; require `unsafe` |
| inline asm | `asm(template [, ...])` | see 6.14; requires `unsafe` |

The atomic builtins lower to GCC/Clang sequentially consistent `__atomic_*`
operations and are available in minimal/freestanding builds when the target
compiler supports the type. `asm` lowers to GNU extended asm and is likewise
restricted to the GNU C toolchain extensions documented in 6.14.

## 10. Memory model

There is no manual memory management in Fennec source. String concatenation
and other compiler-managed results allocate from an arena. An `arena { ... }`
block releases allocations made within it on block exit (including early
returns); allocations outside any arena block remain until process exit. In a
hosted executable the full runtime releases the remaining arena at process
exit (`atexit`). In freestanding builds no allocator is assumed: allocation
helpers panic when no allocator is installed, and the kernel profile rejects
allocating helpers entirely. `read_bytes` allocates its buffer
directly with `malloc` in hosted builds and is not freed by the arena.

### 10.1 Run-time checks

The generated program aborts with `fennec: ... at line N` instead of hitting C
undefined behaviour for:

- an array, slice or string index outside `[0, len)`
- integer division or `%` by zero, and `INT_MIN / -1` / `INT_MIN % -1`
- a shift count that is negative or at least the operand width
- signed integer overflow in `+`, `-`, `*` and unary `-` (checked with the
  compiler's overflow builtins; unsigned arithmetic wraps as in C)
- dereferencing or indexing a null pointer

Pointer arithmetic itself is not range-checked (it is `unsafe`). Signed
overflow inside compile-time constant initialisers is diagnosed by the C
compiler rather than at run time.

## 11. Errors

All diagnostics use the form:

```
file:line:col: error: message
```

When the source is available, the compiler follows the message with the
offending source line and a caret marking the column:

```
file.fnc:2:1: error: cannot initialise 'x' (int) with string
  2 |     let x: int = "bad"
    | ^
```

The compiler stops at the first error and exits with status 1.

## 12. Static library builds

The `fennec lib` driver command builds a component as a C static library:

```
fennec lib component.fnc -o libfoo.a
```

It writes `libfoo.c` (generated C, kept for audit), `libfoo.h` (public header)
and `libfoo.a`. Library inputs must not define `main`; semantic analysis runs
in library mode where an entry point is not required.

The header declares every non-`extern` function as its generated C symbol
`fn_<name>` with the same parameter and return types as the generated C. It
also declares `F_slice`, `F_<Struct>` typedefs, enum constants, function
pointer and `Result` typedefs, and the optional `fennec_runtime_init()` /
`fennec_runtime_cleanup()` hooks. Shared `F_slice` and `Result` typedefs are
guarded in the header so multiple generated headers can be included in one C
translation unit. It also declares
`fennec_set_panic_hook(void (*handler)(const char *msg, int32_t line))`, an
optional handler invoked when a runtime check fails. A normal hosted executable
exits with status 1 after the handler returns; freestanding and library builds
halt in a loop after the handler returns, so a terminating handler should not
return. Calls in the other direction use the normal `extern "C"` declaration,
with the C host providing the definition.

Library builds use the minimal runtime: the generated C includes only the
headers and helpers the component actually uses. Allocation, files, strings,
formatted output and math are emitted only when referenced, so an
allocation-free component has no libc dependency even without `--freestanding`;
`--freestanding` also removes the libc prelude. Minimal library builds emit no
program entry point. `fennec lib ... --target <cortex-m3|riscv32>` applies the
selected inline-asm constraint allowlist while still emitting the same C and
archive format. In a `fennec.toml`, the optional `target` key applies the same
check to `fennec build`; the command-line `--target` overrides it.

### 12.1 Kernel profile

`fennec lib component.fncx -o libfoo.a --kernel` selects the embedded kernel
profile. It implies `--freestanding` and additionally enforces at compile time:

- `main` is not allowed (the profile is library-only);
- `print`, `printf`, `arg`, `arg_count`, `rand`, `set_allocator`,
  `set_panic_hook`, `set_output`, file helpers, allocating string/hex/base64
  helpers, `string +` and math/libm helpers are rejected;
- generated C has no `__fennec_user_main`, `main`, `_start` or `__fennec_entry`;
- no libc includes or helpers are emitted (only `<stdint.h>`, `<stdbool.h>`,
  `<stddef.h>` and any explicitly imported headers);
- the header does not expose `fennec_runtime_init`,
  `fennec_runtime_cleanup` or `fennec_set_panic_hook`;
- runtime checks call a weak hook
  `void fennec_kernel_panic(const char *msg, int32_t line)` declared in the
  header. The default definition halts in a loop; a host or target support file
  may provide a strong replacement.

Atomics, `asm`, `volatile`, `arena` scopes and `section`/`interrupt` function
attributes can be used in kernel libraries. Atomics and `asm` still require
`unsafe`; their target support is the C compiler's responsibility.

### 12.2 Check command

`fennec check [--target <cortex-m3|riscv32>] file.fnc [more.fnc ...]` parses
and type-checks each input as a separate program without generating C.
`--target` enables the target's inline-asm constraint allowlist. It reports
`fennec: check ok (N files)` on success and uses the normal diagnostic format
and non-zero exit status on failure.

### 12.3 Generated-C quality checks

`python tools/fennec_tools.py c-quality <files...>` is an optional repository
tool for kernel-profile libraries. It runs `fennec lib ... --kernel` twice and
compares the generated `.c` and `.h` output byte for byte, verifies that
`#line` entries stay inside the source bounds, compiles the generated C and a
header probe with strict warnings, and compiles with ASan/UBSan unless
`--no-sanitize` is passed. `--fennec`, `--cc` and `--keep` select the compiler,
host C compiler and retained output directory. This gate checks generated-C
quality on the host; it is not target execution or a language semantic
guarantee.

`examples/cortex_m_app/` is an external Cortex-M3 project that generates
libraries from `examples/modbus_gateway/gateway.fncx` and
`examples/ota_updater/updater.fncx`, supplies its own BSP, startup file,
linker script and `Makefile`, includes both generated headers in one C
translation unit and runs the resulting image under QEMU.
`examples/cortex_m_ota/` likewise builds one kernel library from
`secure_ota.fncx` (ISO-TP, COBS/SLIP framing, streaming updater, Ed25519 OTA
policy verification and OtaAB/OtaBoot helpers) and runs its own BSP/QEMU image
covering signed classic-CAN and CAN FD transfers, rollback and power-loss cuts.
`examples/cortex_m_cmake/` is a CMake project that generates the gateway and
updater kernel libraries as custom build steps, links them with the external
BSP under Cortex-M3, and runs a UART Modbus/OTA exchange against a simulated
peer in QEMU. All three projects are integration evidence on QEMU, not language
or target correctness guarantees beyond the tested paths.

## 13. Cross-compilation targets

The `fennec cross` driver command compiles a program to a bare-metal ELF:

```
fennec cross app.fnc --target cortex-m3 -o build/app.elf
fennec cross app.fnc --target riscv32 -o build/app.elf
```

It emits minimal freestanding C (only referenced includes, types and helpers;
no libc prelude) next to the ELF and links it with `-nostdlib` and the
compiler's `libgcc` against the files in `targets/<target>/` (startup code,
linker script and a small support file providing `putchar` over the target
UART and `fennec_target_exit(int)`).

Defined targets:

- `cortex-m3`: Thumb-2 Cortex-M3 via `arm-none-eabi-gcc`; vector table at
  0x0, RAM at 0x20000000, UART0 at 0x4000C000 (QEMU `lm3s6965evb`),
  semihosting exit via `bkpt 0xAB` (SYS_EXIT, reason 0x20026 for success).
- `riscv32`: RV32I via `riscv64-unknown-elf-gcc -march=rv32i -mabi=ilp32`;
  entry at 0x80000000, NS16550 UART at 0x10000000 and SiFive test finisher at
  0x100000 (QEMU `virt`, `-bios none`).

`fennec cross` applies the selected target's inline-asm constraint allowlist
during semantic checking, as described in section 6.14. The same allowlist is
available without cross-compiling through `fennec check --target`,
`fennec lib --target`, `fennec build --target` and the optional `target` key
in `fennec.toml`; those commands do not select a target C compiler by
themselves.

`--cc <compiler>` overrides the compiler selected for the target. Atomic
builtins are emitted as GNU `__atomic_*` operations and require the target
compiler to support the requested width; the `riscv32` target currently uses
`-march=rv32i` without the A (atomic) extension, while Cortex-M3 supports
32-bit libatomic/compiler atomic sequences. Verify the generated instructions
and any `libatomic` dependency for the selected target.

## 14. Grammar (EBNF)

```
program     = { import | extern | function | struct | enum | const | global } EOF ;
const       = "const" IDENT ":" type "=" expr [ ";" ] ;
global      = "global" IDENT ":" type "=" expr [ ";" ] ;
import      = "import" ( IDENT { "." IDENT } | STRING ) [ ";" ] ;
extern      = "extern" [ STRING ] "func" IDENT
              "(" [ param { "," param } [ "," "..." ] ] ")"
              [ "->" type ] [ ";" ] ;
attr        = "section" "(" STRING ")" | "interrupt" ;
function    = { attr } "func" IDENT "(" [ param { "," param } ] ")"
              [ "->" type ] block ;
param       = type IDENT ;
struct      = "struct" [ "packed" ] IDENT
              "|>" { IDENT ":" type [ "," | ";" ] } "<|" ;
enum        = "enum" IDENT "|>" { IDENT [ "," | ";" ] } "<|" ;
block       = ( "|>" { statement } "<|" | "{" { statement } "}" ) ;

statement   = let | print | if | while | for | return | defer | match
            | switch | break | continue | unsafe | arena | expr_stmt ;
unsafe      = "unsafe" block ;
arena       = "arena" block ;
let         = "let" binding_pattern [ ":" type ] "=" expr [ ";" ] ;
print       = "print" "(" expr { "," expr } ")" [ ";" ] ;
if          = "if" ( "let" rpattern "=" expr | expr ) block
              [ "else" ( if | block ) ] ;
while       = "while" ( "let" rpattern "=" expr | expr ) block ;
for         = "for" IDENT "in" expr [ ".." expr ] block ;
return      = "return" [ expr ] [ ";" ] ;
defer       = "defer" statement ;
match       = "match" expr "|>" { arm } "<|" ;
switch      = "switch" expr "|>" { case } "<|" ;
case        = ( "case" expr | "else" ) block [ ";" ] ;
arm         = pattern [ "if" expr ] "=>" ( statement | block ) [ ";" ] ;
rpattern    = ( "Ok" | "Err" ) [ "(" binding_pattern ")" ] ;
binding_pattern = "_" | IDENT
                | IDENT "{" [ field_pattern { "," field_pattern } [ "," ] ] "}"
                | "[" binding_pattern { "," binding_pattern } [ "," ] "]" ;
field_pattern = IDENT [ ":" binding_pattern ] ;
pattern     = "_" | "true" | "false" | [ "-" ] INT [ ".." [ "=" ] INT ]
            | IDENT "." IDENT | rpattern ;
expr_stmt   = expr [ ";" ] ;

expr        = assign ;
assign      = or [ "=" assign ] ;
or          = and { "||" and } ;
and         = bitor { "&&" bitor } ;
bitor       = bitxor { "|" bitxor } ;
bitxor      = bitand { "^" bitand } ;
bitand      = equality { "&" equality } ;
equality    = compare { ( "==" | "!=" ) compare } ;
compare     = shift { ( "<" | "<=" | ">" | ">=" ) shift } ;
shift       = add { ( "<<" | ">>" ) add } ;
add         = mul { ( "+" | "-" ) mul } ;
mul         = unary { ( "*" | "/" | "%" ) unary } ;
unary       = ( "!" | "-" | "+" | "~" | "&" [ "mut" ] | "*" ) unary
            | cast ;
cast        = postfix { "as" type } ;
postfix     = primary { "(" [ expr { "," expr } ] ")"
                      | "[" expr [ ".." expr ] "]" | "." IDENT | "?" } ;
primary     = INT | DOUBLE | STRING | "true" | "false" | "null" | IDENT
            | "sizeof" "(" type ")"
            | "offsetof" "(" IDENT "," IDENT ")"
            | "[" [ expr { "," expr } ] [ ";" INT ] "]"
            | IDENT "{" [ IDENT ":" expr { "," IDENT ":" expr } ] "}"
            | "(" expr ")" ;

type        = "volatile" type | "ptr" "<" type ">"
            | "ref" "<" type ">" | "refmut" "<" type ">"
            | "fn" "(" [ type { "," type } ] ")" [ "->" type ] | IDENT
            | "array" "<" type "," INT ">"
            | "slice" "<" type ">" | "Result" "<" type "," type ">"
            | "noreturn" ;
```

