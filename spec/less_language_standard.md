# The Less Programming Language Specification

## Standard Version 1.7 — Formal Normative Reference

**Document Status:** Official Normative Language Standard.

**Target Audience:** Compiler engineers, language tool authors, runtime developers, and systems/game programmers.

**Domain of Application:** Real-time game engines, graphics pipelines, high-performance systems programming, and high-reliability software.

## 1. Introduction and Architectural Principles

### 1.1. Core Philosophy

The **Less** programming language combines clean syntax, ergonomics, and rapid readability with raw execution speed, deterministic memory control, and zero-cost abstractions.

### 1.2. Execution Model

* **Ahead-of-Time (AOT) Compilation:** Source code compiles directly to native machine code or object files (`.o`, `.obj`) targeting modern processor architectures (x86_64, ARM64, WebAssembly).

* **Zero Garbage Collection (No-GC):** The language contains no tracing, generational, or stop-the-world garbage collectors. Memory is managed with 100% deterministic frame times.

* **Deterministic Lifetime Management:** Object lifetimes are governed by linear move semantics (RAII), explicit non-moving references (`&Type` / `const &Type`), compile-time escape analysis, stack-allocated value types, explicit memory arenas, and non-owning safe slices (`T[..]`).

### 1.3. Source Text & File Encoding

* Source text MUST be encoded in **UTF-8**.

* Identifiers are case-sensitive (`Player` and `player` are distinct).

* The canonical file extension is `.les`. The compiler also recognizes `.lss` and `.less`. Within each import directory it checks `.les`, then `.lss`, then `.less`.

## 2. Lexical Grammar and Tokenization

### 2.1. Whitespace and Mandatory Semicolons

* Whitespace characters (spaces, horizontal tabs `\t`, carriage returns `\r`, newlines `\n`) serve solely to separate tokens and are otherwise discarded outside string/character literals.

* Semicolons (`;`) are **mandatory** at the end of every statement and declaration (consistent with C++ and C#).

* There is no ambiguous Automatic Semicolon Insertion (ASI). A statement continues across lines until a terminating `;` is encountered:

  ```
  foo
  (x); # Fully legal multi-line invocation without parsing ambiguity
  
  ```

### 2.2. Comments

* Comments begin with the hash symbol `#` and extend to the end of the line.

```
# This is a single-line comment
int score = 100; # Trailing comment

```

### 2.3. Reserved Keywords

The compiler reserves exactly **61 keywords**:

| 

| **Category** | **Keywords** | 
| **Modules & FFI** | `import`, `from`, `export`, `as`, `extern` | 
| **Primitive Types** | `void`, `bool`, `char`, `byte`, `short`, `int`, `long`, `float`, `double`, `string`, `type` | 
| **Fixed-Width Types** | `i8`, `i16`, `i32`, `i64`, `u8`, `u16`, `u32`, `u64`, `f32`, `f64`, `usize`, `isize` | 
| **Type Inference** | `var` | 
| **OOP & Declarations** | `struct`, `class`, `enum`, `interface`, `this`, `super`, `static`, `operator`, `extends`, `implements`, `virtual`, `override`, `final`, `abstract`, `extension`, `get`, `set` | 
| **Visibility** | `public`, `private`, `protected` | 
| **Memory & Layout** | `new`, `mut`, `const`, `unsafe`, `inline`, `sizeof`, `alignas`, `packed`, `offsetof` | 
| **Control Flow** | `if`, `else`, `while`, `for`, `in`, `break`, `continue`, `return` | 
| **Pattern Matching** | `switch`, `case`, `default` | 
| **Error Handling** | `exception`, `try`, `catch`, `throw`, `throws` |
| **Concurrency & Meta** | `async`, `await`, `comptime` | 
| **Literals** | `true`, `false`, `null` | 

### 2.4. Literals

1. **Integer Literals:**

   * Decimal: `0`, `42`, `1920`.

   * Hexadecimal: `0x0`, `0xFF`, `0x7FFF_FFFF`.

   * Binary: `0b0000_0001`, `0b1010_1100`.

2. **Floating-Point Literals:**

   * Standard: `0.0`, `3.14159`, `1080.5`.

   * Scientific notation: `1e-4`, `2.5e3`.

   * Explicit single-precision suffix: `1.0f`.

3. **Character Literals:**

   * Byte character (`char`): Enclosed in single quotes: `'a'`, `'+'`, `'\n'`, `'\''`, `'\0'`. Exactly 1 byte (ASCII code unit / `u8`).

4. **String Literals:**

   * Standard ASCII/byte string enclosed in double quotes: `"Hello, World!\n"`.

   * Escape sequences: `\n`, `\t`, `\r`, `\\`, `\"`, `\0`, `\xHH`.

5. **Interpolated Strings:**

   * Prefixed with `$"`: `$"Player: {name}, Health: {hp}/{maxHp}"`.

   * Embedded expressions inside `{}` are evaluated at runtime and converted to string representations.

6. **Boolean Literals:** `true`, `false`.

7. **Null Literal:** `null`.

### 2.5. Operators, Exponentiation, and Precedence

* **Exponentiation (`^`)**: Precedence Level 2. Binds tighter than unary operators and binary arithmetic, matching standard mathematical convention (e.g., `-2 ^ 2` evaluates as `-(2 ^ 2) == -4`). For integers, `a ^ b` computes integer exponentiation via binary exponentiation ($O(\log b)$) without floating-point conversion. If the exponent is a constant integer known at compile time (e.g., `x ^ 2`), the compiler inlines it directly into multiplications (`x * x`).

* **Range Operators (`..`, `..=`)**: Precedence Level 7 (below shift, additive, multiplicative, and exponentiation). In `0 .. count - 1` or `0 .. 10 ^ 2`, the arithmetic expressions are evaluated first, forming ranges `0 .. (count - 1)` and `0 .. 100`.

  * **Inclusive Range Restriction:** The `..=` operator strictly requires an explicit right operand (`arr[start..=end]` or `arr[..=end]`). An open-ended `arr[start..=]` or `arr[..=]` is semantically invalid and rejected at compile time.

* **Bitwise XOR (`^^`)**: Precedence Level 11. Symmetrical with `&&` and `||`. Disambiguates cleanly from algebraic exponentiation `^`.

| **Precedence** | **Operators** | **Description** | **Associativity** | 
| 1 (Highest) | `.` `?.` `()` `[]` `sizeof` `offsetof` | Member access, safe navigation, call, indexing, intrinsics | Left-to-right | 
| 2 | `^` | Exponentiation (power) | **Right-to-left** | 
| 3 | `!` `~` `-` `+` `*` `&` `await` | Unary logical NOT, bitwise NOT, negation, pointer deref/addr, await | Right-to-left | 
| 4 | `*` `/` `%` | Multiplicative | Left-to-right | 
| 5 | `+` `-` | Additive | Left-to-right | 
| 6 | `<<` `>>` | Bitwise shift | Left-to-right | 
| 7 | `..` `..=` | Range formation | Left-to-right | 
| 8 | `<` `<=` `>` `>=` `as` | Relational and type cast | Left-to-right | 
| 9 | `==` `!=` | Equality | Left-to-right | 
| 10 | `&` | Bitwise AND | Left-to-right | 
| 11 | `^^` | Bitwise XOR | Left-to-right | 
| 12 | `|` | Bitwise OR | Left-to-right | 
| 13 | `&&` | Logical AND | Left-to-right | 
| 14 | `||` | Logical OR | Left-to-right | 
| 15 | `??` | Null-coalescing | Right-to-left | 
| 16 | `->` | Lambda arrow | Right-to-left | 
| 17 (Lowest) | `=` `+=` `-=` `*=` `/=` `%=` `^=` `^^=` `&=` `|=` | Assignment | Right-to-left | 

## 3. The Type System and Data Representation

Module-level aliases can take type parameters. For example, `type Buffer<T> = T[];` makes `Buffer<int>` equivalent to `int[]`. An alias does not create a nominal type. Its arguments are required at the use site, and aliases can be exported like other module declarations.

### 3.1. Primitive Types

All numeric types have fixed, deterministic bit-widths across all targets:

* `bool`: 1 byte (boolean value).

* `char`: 1 byte (raw ASCII code unit / byte, alias `u8`).

* `i8` / `u8` (alias `byte`): 8-bit signed / unsigned integer.

* `i16` / `u16` (alias `short`): 16-bit signed / unsigned integer.

* `i32` (alias `int`) / `u32`: 32-bit signed / unsigned integer.

* `i64` (alias `long`) / `u64`: 64-bit signed / unsigned integer.

* `usize` / `isize`: Pointer-sized unsigned / signed integer matching CPU architecture word size.

* `f32` (alias `float`): 32-bit IEEE 754 single-precision float.

* `f64` (alias `double`): 64-bit IEEE 754 double-precision float.

* `void`: Represents unit / no value.

### 3.2. String Architecture: Fast ASCII `string` vs Unicode `uString`

1. **`string` (Blazing Fast ASCII / Byte String):**

   * In-place mutable continuous buffer of 1-byte `char` elements.

   * Guaranteed $O(1)$ subscript indexing and mutation:

     ```
     string title = "game";
     title[0] = 'G'; # O(1) in-place byte mutation
     char b = title[0]; # Returns 'G' (1 byte)
     
     ```

   * Ideal for: Game engine internal buffers, HUD counters, asset paths, protocol commands, hashes, and ASCII UI.

   * Mutability is default; `const string` enforces immutability.

2. **`uString` (Dedicated Unicode String Class in `std.text`):**

   * Dedicated class designed specifically for internationalization, localized dialogue, and full Unicode/UTF-8 support.

   * Manages variable-length multi-byte characters and grapheme clusters safely without corrupting memory:

     ```
     import std.text;
     
     uString greeting = "Привет, мир! 🚀";
     int charCount = greeting.characterCount();
     greeting.insert(7, "прекрасный ");
     
     ```

### 3.3. Null Safety System

1. **Non-Nullable by Default:** Every type `T` is guaranteed to contain a valid instance. Assigning `null` to `T` produces a compile-time error.

2. **Nullable Types (`T?`):** If an entity can be absent, it must be explicitly typed with `?`: `Player? target = null;`.

3. **Safe Navigation (`?.`):** `target?.takeDamage(10);`.

4. **Null-Coalescing (`??`):** `int currentHp = target?.health ?? 0;`.

5. **Flow-Sensitive Typing:** Checking a nullable variable against `null` automatically promotes it to non-nullable inside the guarded scope.

6. **Nullable class borrows:** A local `Player?` owns its value when present. A parameter declared `Player? target` borrows for reading by default. `Player?&` and `const Player?&` explicitly denote writable and read-only nullable borrows. A borrow of a derived instance through a base type preserves virtual dispatch. Borrowing does not extend the lifetime of an instance.

### 3.4. Composite and Aggregate Types

1. **Tuples:**

   * **Unit Tuple:** `()` (zero elements, represents unit / `void`).

   * **Single-Element Tuple:** Formed with a **mandatory trailing comma `(x,)`** to prevent ambiguity with parenthesized grouping `(x)`.

   * **Multi-Element Tuple:** `(1920, 1080)` has type `(int, int)`.

   * Member access by index: `tuple.0`, `tuple.1`.

2. **Multi-Dimensional Arrays, Vectors and Slices:**

   * The type grammar supports recursive nesting via `{ "[" [ IntegerLiteral | ".." ] "]" }`:

     * `int[10][20]`: 2D fixed-size stack array (contiguous memory).

     * `int[][]`: Vector of dynamic vectors.

     * `int[..][]`: Vector of safe slices.

3. **Safe Slices (`T[..]`):**

   * Non-owning pointer + length window over contiguous memory buffers.

   * Slicing supports open, half-open, and full ranges:

     * `arr[0..10]`: elements 0 through 9.

     * `arr[0..=10]`: elements 0 through 10.

     * `arr[..10]`: from start to index 9.

     * `arr[10..]`: from index 10 to end of buffer.

     * `arr[..]`: whole buffer as a non-owning slice.

4. **Dictionaries / Maps (`[KeyType: ValueType]`):** Fast hash tables (`[string: int] inventory;`).

### 3.5. Mutability Semantics (`mut` vs `const`)

* **Mutable by Default:** Variables, fields, and parameters are mutable by default (`var x = 5;`, `int x = 5;`).

* **Explicit Mutability Annotation (`mut`):** Developers MAY explicitly write `mut` to emphasize mutability (`mut var x = 5;`, `mut int x = 5;`, `mut speed = 20;`).

* **Inferred Constants (`const`):** `const score = 100;` or `const int score = 100;` guarantees the variable cannot be mutated.

* **Mutual Exclusivity Rule:** `const` and `mut` CANNOT be combined in the same declaration context. Using both (e.g., `const mut int x = 5;` or `mut const var x = 5;`) is a compile-time error.

### 3.6. Field Initialization Semantics

* Fields of `struct` and `class` types declared without an explicit initializer (`int x;`) are **guaranteed to be zero-initialized (0, 0.0, false, null)** upon allocation. No uninitialized garbage memory or undefined behavior exists.

## 4. Memory Model, Ownership, and Reference Semantics

### 4.1. Separation of `struct` and `class`

* **`struct` (Value Type):**

  * Stored inline (on the stack or directly inside a containing struct/array).

  * Local variables store the value directly. An ordinary parameter borrows its argument for reading, as specified in section 4.5.

  * Zero vtable overhead, zero heap allocation, no object header.

  * Can implement interfaces via **stack fat-pointers** `[data_ptr, vtable_ptr]` with zero heap allocations.

* **`class` (Reference Type):**

  * Governed by **Linear / Unique Ownership (Move Semantics)**.

  * When assigned (`var b = a;`), **ownership moves** from `a` to `b`. After move, `a` becomes invalid, and any subsequent read of `a` triggers a compile-time *use-after-move* error.

  * When leaving scope, the destructor `~T()` of the owner is executed deterministically.

  * **Conditional Moves & Drop Flags:** If a move occurs inside a conditional branch (`if cond { b = a; }`), the compiler allocates an internal 1-bit drop flag on the stack to guarantee `~T()` is only executed at scope exit if the instance has not been moved.

* **Prohibition of Partial Moves:** Moving individual fields out of a `class` or `struct` instance (e.g., `var w = e.window;`) is strictly prohibited. Accessing fields of an existing instance without moving ownership is performed via non-moving references (`&e.window`). To extract and replace an inner field, the explicit standard library swap function `std.memory.replace(&e.field, new_value)` MUST be used.

### 4.2. Universal Reference Syntax (`Type&` and `const Type&`)

Less integrates reference semantics directly into the type system using the `&` type constructor:

1. **Mutable Reference (`Type&`):**

   * Because Less is mutable by default, `Type&` denotes a mutable non-moving borrow:

     ```
     Window w((1920, 1080), "Main Window");
     Window& winRef = w; # winRef borrows w and can mutate it
     winRef.style.fullscreen = true;
     
     ```

2. **Immutable Reference (`const Type&`):**

   * Read-only borrow:

     ```
     const Window& readOnlyRef = w;
     # readOnlyRef.style.fullscreen = false; # COMPILER ERROR
     
     ```

### 4.3. Compile-Time Escape Analysis for Slices and References

* **Escape Analysis Rule:** The compiler statically checks the origin of all `&Type` references and slices (`T[..]`).

* A function is statically prohibited from returning a slice or `Type&` that points to local stack memory (e.g., `int[64] stack; return stack[0..10];` is rejected at compile time).

* A tracked borrow restricts operations that would invalidate any of its possible origins. The compiler may release that restriction after the last possible use. An alias, deferred action, or later loop iteration can keep the borrow live.

* Slices and `&Type` references may only be returned if they originate from heap allocations, function arguments with equal or greater lifetimes, or memory arenas enclosing the caller.

### 4.4. Lambda Closures and Variable Capture

* **Default Capture (By Reference `&`):** Lambdas capture outer variables by reference (`&`) by default for maximum performance. Such lambdas are stack-scoped and CANNOT be returned from the enclosing function.

* **Explicit `this` Capture:** Inside instance methods, `this` can be explicitly captured via `[this]` or `[&this]`:

  ```
  var onClick = [this]() -> { this.update(); };
  
  ```

* **Escaping Closures (`new` modifier):** If a lambda must escape its declaring scope or be transferred across threads, captured variables must be explicitly copied/moved via `new`:

  ```
  var callback = [new data]() -> { process(data); };
  
  ```

### 4.5. Parameter Passing and the Native ABI

1. **Primitive values:** Ordinary scalar parameters are passed by value.

2. **Default borrow:** An ordinary parameter of a concrete struct type, class type, or `string` borrows its argument for reading without copying. Struct size does not change this rule. For example, `void inspect(Point point)` borrows the original `Point` value.

3. **Explicit access:** `const Point& point` explicitly requests a read-only borrow. `Point& point` requests a mutable borrow. `new Point point` requests a separate copy, with the type's normal copy rules. The prefix reference spellings `const &Point` and `&Point` are also accepted.

4. **Other parameter forms:** An unconstrained generic parameter written as `T value` follows generic value-passing rules. Explicit `const T&` and `T&` request borrows. Built-in arrays, slices, raw pointers, and coroutine handles retain their own passing rules.

5. **Native calls:** These source-level rules do not prescribe registers or a platform calling convention. An `extern "C"` declaration uses its declared signature and the target C ABI.

### 4.6. Memory Layout: Alignment and Packing

1. **`alignas(N)`**: Enforces explicit byte alignment (`alignas(16) struct Vector4 { ... };`).

2. **`packed struct`**: Eliminates padding bytes between fields (`packed struct PacketHeader { ... };`).

3. **`offsetof(Type, Field)`**: Compile-time constant byte offset (`usize offset = offsetof(Vertex, uv);`).

### 4.7. The `unsafe` Subsystem

A function or operator declared with the `unsafe` modifier requires an unsafe context at the call site. The declaration marks the calling contract. Raw memory operations inside its body still require their own unsafe context. The prefix can cover one statement or one expression.

* Raw pointer arithmetic and direct memory manipulation are strictly restricted to `unsafe` contexts:

  ```
  unsafe byte* vram = getFramebuffer();
  unsafe {
      *vram = 0xFF;
      vram++;
  }
  
  ```

* **Safe Bridging:** Raw pointers can be converted into safe, bounds-checked slices via standard library:

  ```
  u32[] safePixels = std.memory.asSlice(rawPixelPtr, width * height);
  
  ```

## 5. Object-Oriented Programming

### 5.1. Scoped Access Specifiers & Constructors

* Scoped access blocks use braces: `public: { ... }`, `private: { ... }`.

* **Constructor Disambiguation Rule:** If a member declaration inside a `class` or `struct` has no return type and its identifier exactly matches the enclosing type's name (`Player(...)`), it is semantically bound as `ConstructorDecl`.

* A field whose type lacks a default constructor can be initialized at its declaration or by an assignment at the beginning of each constructor. Such assignments follow an optional `super(...)` call and follow field declaration order. The initializer may use parameters and functions that do not need the partially constructed receiver. After initialization, an assignment to that field uses its ordinary assignment rules.

### 5.2. Static Classes (`static class`)

A `static class` serves as a namespace container for static methods, static fields, and constants:

```
public static class MathUtils {
    public const f32 PI = 3.14159265;

    public static f32 clamp(f32 val, f32 minVal, f32 maxVal) {
        if val < minVal { return minVal; }
        if val > maxVal { return maxVal; }
        return val;
    }
};

```

**Static Class Constraints (Enforced at Compile Time):**

1. **Cannot be Instantiated:** Writing `new MathUtils()` or `MathUtils m;` is a compile-time error.

2. **Cannot be Generic:** A static class cannot declare generic type parameters (no `<T>`).

3. **No Inheritance:** A static class cannot extend any class (`extends`), implement interfaces (`implements`), or be inherited by other classes.

4. **No Instance Lifecycle:** A static class cannot declare instance constructors or destructors (all members must be `static` or `const`).

5. **Compiler Diagnostic Requirement:** The semantic analyzer MUST raise a compile-time error if a class declared with `static` contains a `ConstructorDecl`, `DestructorDecl`, or any member without the `static` or `const` modifier.

Regular classes and structs can declare static methods, fields, and properties. Access them through the type, for example `Counter.increment()` or `Counter.total`. A static method or static field initializer has no implicit receiver. Static fields belong to the declaring type, and each specialization of a generic type has its own static fields. Const fields in static classes are implicitly static.

At module scope, `static` gives a function or variable internal linkage and is incompatible with `export`. A block-local static variable has block scope and retains its value between calls. Its initializer runs the first time execution reaches the declaration. Initialization must not recursively enter the same declaration. Static storage requires an owned value. Borrowed references, slices, and closures cannot be stored in a static variable. Concurrent mutation of shared state requires synchronization.

### 5.3. Inheritance, Virtual Dispatch, and `final`

1. **Single Class Inheritance:** `class Warrior extends Entity implements IDamageable, IRenderable { ... };`.

2. **Static Dispatch by Default:** Methods are non-virtual by default, allowing direct inlining.

3. **Dynamic Polymorphism:** Requires explicit `virtual` in the base class and `override` in derived classes.

4. **Devirtualization via `final`:** Marking a class or method `final` enables complete compiler devirtualization.

5. **Constructor Chaining via `super`:** Base constructors are called via `super(...)` inside the constructor body.

### 5.4. Operator Overloading with Explicit Return Types

Operator declarations strictly require an explicit return type:

```
override Vector2<T> operator+(Vector2<T> other) {
    return Vector2<T>(x + other.x, y + other.y);
}

```

### 5.5. Target-Typed Constructor Literals

Passing a tuple literal where a type is statically expected implicitly invokes that type's constructor:

```
Window w((1920, 1080), "Main Window");
# Invokes Window(Vector2<int>(1920, 1080), "Main Window");

```

## 6. Algebraic Enums (Tagged Unions)

Enums carry strongly typed tuple payloads:

```
enum GameEvent {
    KeyDown(Key key),
    MouseMove(int x, int y),
    PlayerDamaged(int damage, string source),
    Quit
};

```

* **Zero-Allocation Layout:** Represented on the stack as `{ u32 tag, union payload }`.

* **Pattern Matching:** Exhaustiveness-checked pattern matching in `switch`.

## 7. Control Flow Statements

### 7.1. Branching (`if-else`)

```
if health <= 0 {
    die();
} else if health < 25 {
    flashRedAlert();
} else {
    normalUpdate();
}

```

### 7.2. Loop Constructs

Less supports **4 distinct `for` loop forms**:

1. **Classical C-Style Loop (with clean `ForInit` and empty section support):**

   ```
   for (int i = 0; i < count; i += 2) {
       processPair(i);
   }
   for (;;) { # Infinite loop
       updateEngine();
   }
   
   ```

2. **Collection Iteration:** `for enemy in enemies { enemy.update(); }`.

3. **Tuple-Unpacked Indexed Iteration:** `for (index, enemy) in enemies { ... }`.

4. **Range Iteration:** `for i in 0..10 { ... }`.

### 7.3. The `switch` Expression

`switch` can be used as an expression yielding a value:

```
float result = switch operatorChar {
    case '+': a + b;
    case '-': a - b;
    case '*': a * b;
    case '/': a / b;
    default: 0.0;
};

```

## 8. Error Handling and Zero-Cost Cleanup

### 8.1. Tagged Return Value ABI (No Heavy Exception Unwinding)

* Functions declaring `throws` return a register pair `{ Value, ErrorCode }` under the hood.

* When an error is thrown, the compiler generates local branch jumps. Local variables in the current function are destroyed deterministically in reverse order of declaration before transferring control.

### 8.2. Checked Signature Contracts

`exception` declares a named value type with the same fields and construction rules as `struct`. Both forms can be used as error payload types. A single type may follow `throws` directly. A list with multiple types requires parentheses. A handler or a `throws` clause must match the payload type, including its generic arguments. Transparent aliases refer to the same payload type.

```less
exception InvalidNumber { int value; };

int check(int value) throws InvalidNumber {
    if value < 0 { throw InvalidNumber(value); }
    return value;
}
```

```less
float parseEquation(string s) throws (ConversionError, IOError);

```

### 8.3. Scope-Level `catch`

Protects all subsequent instructions in the enclosing block without nesting:

```
float parseNumber(string str) throws (ConversionError) {
    catch (ConversionError e) {
        console.print(e);
        return 0.0;
    };

    float a = str.extract(0, 5).convert<float>();
    float b = str.extract(5, 10).convert<float>();
    return a + b;
}

```

**Termination Requirement:** Every path in a scope-level `catch` block must terminate with `return`, `throw`, or a call to the runtime `panic` intrinsic. Falling through is a compile-time error.

### 8.4. Multiple Handlers on a `try` Block

A `try` block can have multiple typed handlers. The first handler matching the exact error type runs. Two handlers in the same chain cannot name the same type, including through an alias. Each binding is local to its handler. An error raised by a handler is checked against enclosing handlers and the function signature. A following `catch` with a trailing semicolon is a scope-level handler for subsequent statements.

## 9. Concurrency, Metaprogramming & FFI

### 9.1. Asynchronous Programming (`async` / `await`) and Coroutine Frames

An `async R f(...)` declaration returns `Task<R>` to its caller. Its body returns values of type `R`, and `await` unwraps the task result. The explicit `async Task<R> f(...)` spelling is equivalent.

* Async functions compile to state machines with zero hidden heap allocations.

* Coroutine frames can be bound to specific allocators: `async(allocator) Task<Texture> loadTextureAsync(...)`.

### 9.2. Compile-Time Metaprogramming (`comptime`) and Type Reflection

Functions or expressions marked `comptime` execute inside the compiler's interpreter during compilation.

### 9.3. C Foreign Function Interface (`extern "C"`)

Enables direct, zero-overhead calling of C and C++ ABI libraries.

## 10. Module System & File Layout

1. **File = Module Mapping:** `engine/graphics/renderer.les` maps to `import engine.graphics.renderer;`.

2. **Export Visibility (`export`):** Declarations marked with `export` are public. All others are private to the file.

3. **Import Forms:** `import std.window;`, `import * from std.math;`, `import { Texture, Shader } from std.graphics;`.

4. A whole-module import without `as` uses its full path as a qualifier. For `import std.window;`, write `std.window.Window` or refer to the visible exported name `Window` directly. Use `import std.window as win;` for `win.Window`. No alias is derived from the final path segment.

5. A single-segment import that resolves to a sibling file uses a leading dot at the point of use. With `import input;`, write `.input.InputController` or use the imported name `InputController` directly. An explicit alias replaces the qualifier.

## 11. Standard Library Reference (`std.*`)

| **Module** | **Description** | **Key Types / Functions** | 
| **`std.window`** | Window creation, events, display modes | `Window`, `WindowStyle`, `VideoMode` | 
| **`std.input`** | Keyboard, mouse, and gamepad polling | `Input`, `Keyboard`, `Mouse`, `Gamepad`, `Key` | 
| **`std.graphics`** | 2D/3D hardware renderer, textures, shaders | `Renderer`, `Texture`, `Shader`, `Color`, `Vertex` | 
| **`std.math`** | Game math, vectors, matrices, transforms | `Vector2<T>`, `Vector3<T>`, `Matrix4`, `Quaternion`, `clamp`, `lerp` | 
| **`std.time`** | High-precision timers, frame deltas, FPS | `Clock`, `TimeSpan`, `deltaTime`, `sleep` | 
| **`std.audio`** | Sound effects playback and music streaming | `AudioDevice`, `Sound`, `Music` | 
| **`std.console`** | Fast console I/O and formatted logging | `print`, `read_string`, `setColor` | 
| **`std.fs`** | File system, binary streaming, asset loading | `File`, `Directory`, `readBytes`, `writeText` | 
| **`std.memory`** | Memory arenas, placement allocators, slices | `Allocator`, `Arena`, `asSlice`, `copyMemory` | 
| **`std.text`** | Unicode `uString` class, graphemes, code points | `uString`, `TextEncoder`, `UnicodeCategory` | 
| **`std.error`** | Base error hierarchy and conversion errors | `Error`, `IOError`, `ConversionError` | 

## 12. Complete and Unambiguous EBNF Grammar

```
Program         ::= { TopLevelDecl } ;

TopLevelDecl    ::= ImportDecl 
                  | ExportDecl 
                  | ExternDecl 
                  | ClassDecl 
                  | StructDecl 
                  | EnumDecl 
                  | InterfaceDecl 
                  | ExtensionDecl 
                  | FunctionDecl 
                  | VarDecl ;

ImportDecl      ::= "import" ( "*" "from" DottedName
                             | "{" IdentifierList "}" "from" DottedName
                             | DottedName [ "as" Identifier ] ) ";" ;

ExportDecl      ::= "export" ( ClassDecl | StructDecl | EnumDecl | InterfaceDecl | FunctionDecl | VarDecl ) ;
ExternDecl      ::= "extern" StringLiteral "{" { FunctionSignature [ "as" Identifier ] ";" } "}" ;

Type            ::= [ "unsafe" ] [ "const" ] [ "&" ] BasicType [ "?" ] { "[" [ IntegerLiteral | ".." ] "]" } ;
BasicType       ::= "void" | "bool" | "char" | "byte" | "short" | "int" | "long" 
                  | "float" | "double" | "string" | "type"
                  | "i8" | "i16" | "i32" | "i64" | "u8" | "u16" | "u32" | "u64" | "f32" | "f64"
                  | "usize" | "isize"
                  | "[" Type ":" Type "]"
                  | "(" TypeList ")"
                  | Identifier [ "<" TypeList ">" ] ;

FunctionDecl    ::= [ "async" [ "(" Expression ")" ] ] [ "comptime" ] [ "inline" ] [ AccessModifier ] 
                    [ "static" ] [ "virtual" | "override" | "final" | "abstract" ]
                    [ "unsafe" ] Type Identifier [ "<" GenericParamList ">" ] "(" [ ParamList ] ")" [ ThrowsClause ] ( Block | ";" ) ;

ThrowsClause    ::= "throws" ( Type | "(" TypeList ")" ) ;

FunctionSignature ::= Type Identifier "(" [ ParamList ] ")" ;

ParamList       ::= Param { "," Param } ;
Param           ::= [ "new" ] Type Identifier [ "=" Expression ] ;

ClassDecl       ::= [ "final" | "abstract" | "static" ] [ AccessModifier ] "class" Identifier [ "<" GenericParamList ">" ]
                    [ "extends" Identifier ] [ "implements" IdentifierList ] "{" { ClassMember } "}" [ ";" ] ;

StructDecl      ::= [ "packed" ] [ "alignas" "(" IntegerLiteral ")" ] [ AccessModifier ] 
                    ( "struct" | "exception" ) Identifier [ "<" GenericParamList ">" ] "{" { StructMember } "}" [ ";" ] ;

EnumDecl        ::= [ AccessModifier ] "enum" Identifier "{" { EnumMember [ "," ] } "}" [ ";" ] ;
EnumMember      ::= Identifier [ "(" TypeList ")" ] [ "=" IntegerLiteral ] ;

InterfaceDecl   ::= [ AccessModifier ] "interface" Identifier [ "<" GenericParamList ">" ] "{" { InterfaceMember } "}" [ ";" ] ;
ExtensionDecl   ::= "extension" [ "<" GenericParamList ">" ] Type "{" { FunctionDecl } "}" [ ";" ] ;

AccessModifier  ::= "public" | "private" | "protected" ;

ClassMember     ::= ScopedAccessBlock 
                  | ConstructorDecl 
                  | DestructorDecl 
                  | PropertyDecl 
                  | OperatorDecl 
                  | FunctionDecl 
                  | VarDecl ;

StructMember    ::= ScopedAccessBlock 
                  | ConstructorDecl 
                  | DestructorDecl 
                  | OperatorDecl 
                  | FunctionDecl 
                  | VarDecl ;

ScopedAccessBlock ::= AccessModifier ":" "{" { ClassMember } "}" ;

ConstructorDecl ::= Identifier "(" [ ParamList ] ")" Block ;
DestructorDecl  ::= "~" Identifier "(" ")" Block ;

PropertyDecl    ::= [ AccessModifier ] Type Identifier "{" 
                    [ "get" ( "->" Expression ";" | Block ) ] 
                    [ "set" [ "(" Identifier ")" ] ( "->" Expression ";" | Block ) ] 
                    "}" ;

OperatorDecl    ::= [ "override" ] [ "unsafe" ] Type "operator" OverloadableOp "(" [ ParamList ] ")" [ "const" ] [ ThrowsClause ] Block ;
OverloadableOp  ::= "()" | "[]" | "as" | "+" | "-" | "!" | "~" | "*" | "/" | "%" | "^" | "^^" | "&" | "|"
                  | "<<" | ">>" | "==" | "!=" | "<" | "<=" | ">" | ">=" | "="
                  | "+=" | "-=" | "*=" | "/=" | "%=" | "^=" | "^^=" | "&=" | "|=" | "<<=" | ">>=" ;

Block           ::= "{" { Statement } "}" ;

Statement       ::= VarDecl
                  | IfStmt
                  | WhileStmt
                  | ForStmt
                  | SwitchStmt
                  | ReturnStmt
                  | BreakStmt
                  | ContinueStmt
                  | CatchScopeStmt
                  | TryCatchStmt
                  | UnsafeBlock
                  | ExpressionStmt ;

VarDecl         ::= ( [ "const" | "mut" ] ( "var" | Type ) | "const" | "mut" ) Identifier [ "=" Expression ] ";" ;

IfStmt          ::= "if" Expression Block [ "else" ( IfStmt | Block ) ] ;
WhileStmt       ::= "while" Expression Block ;

ForStmt         ::= "for" "(" [ ForInit ] ";" [ Expression ] ";" [ Expression ] ")" Block
                  | "for" [ "(" ] ( Identifier | IdentifierList ) [ ")" ] "in" Expression Block ;

ForInit         ::= ( [ "const" | "mut" ] ( "var" | Type ) | "const" | "mut" ) Identifier [ "=" Expression ] { "," ( [ "const" | "mut" ] ( "var" | Type ) | "const" | "mut" ) Identifier [ "=" Expression ] }
                  | Expression { "," Expression } ;

SwitchStmt      ::= "switch" Expression "{" { CaseClause } [ DefaultClause ] "}" ;
CaseClause      ::= "case" Pattern [ "if" Expression ] ":" ( Statement | Block | Expression ";" ) ;
DefaultClause   ::= "default" ":" ( Statement | Block | Expression ";" ) ;

Pattern         ::= Literal
                  | DottedName [ "(" [ PatternList ] ")" ]
                  | Identifier
                  | "_" ;

PatternList     ::= Pattern { "," Pattern } ;

CatchScopeStmt  ::= "catch" "(" Type Identifier ")" Block ";" ;
TryCatchStmt    ::= "try" Block CatchClause { CatchClause } ;
CatchClause     ::= "catch" "(" Type Identifier ")" Block ;
UnsafeBlock     ::= "unsafe" Block ;

ReturnStmt      ::= "return" [ Expression ] ";" ;
BreakStmt       ::= "break" ";" ;
ContinueStmt    ::= "continue" ";" ;
ExpressionStmt  ::= Expression ";" ;

Expression      ::= AssignmentExpr ;
AssignmentExpr  ::= LogicalOrExpr [ ( "=" | "+=" | "-=" | "*=" | "/=" | "^=" | "^^=" | "&=" | "|=" ) AssignmentExpr ] ;
LogicalOrExpr   ::= LogicalAndExpr { "||" LogicalAndExpr } ;
LogicalAndExpr  ::= BitwiseOrExpr { "&&" BitwiseOrExpr } ;
BitwiseOrExpr   ::= BitwiseXorExpr { "|" BitwiseXorExpr } ;
BitwiseXorExpr  ::= BitwiseAndExpr { "^^" BitwiseAndExpr } ;
BitwiseAndExpr  ::= EqualityExpr { "&" EqualityExpr } ;
EqualityExpr    ::= RelationalExpr { ( "==" | "!=" ) RelationalExpr } ;
RelationalExpr  ::= RangeExpr { ( "<" | "<=" | ">" | ">=" | "as" ) RangeExpr } ;
RangeExpr       ::= ShiftExpr [ ( ".." | "..=" ) ShiftExpr ] ;
ShiftExpr       ::= AdditiveExpr { ( "<<" | ">>" ) AdditiveExpr } ;
AdditiveExpr    ::= MultiplicativeExpr { ( "+" | "-" ) MultiplicativeExpr } ;
MultiplicativeExpr ::= UnaryExpr { ( "*" | "/" | "%" ) UnaryExpr } ;
UnaryExpr       ::= ( "!" | "~" | "-" | "+" | "await" | "comptime" | "*" | "&" ) UnaryExpr 
                  | PowerExpr ;
PowerExpr       ::= PrimaryExpr [ "^" PowerExpr ] ;

PrimaryExpr     ::= Literal
                  | Identifier
                  | SizeofExpr
                  | OffsetofExpr
                  | "(" Expression ")"
                  | TupleExpr
                  | LambdaExpr
                  | SwitchExpr
                  | NewExpr
                  | PrimaryExpr "[" IndexOrSlice "]"
                  | PrimaryExpr "." Identifier [ "<" TypeList ">" ] [ "(" [ ArgumentList ] ")" ]
                  | PrimaryExpr "?." Identifier [ "(" [ ArgumentList ] ")" ]
                  | PrimaryExpr "(" [ ArgumentList ] ")" ;

IndexOrSlice    ::= [ Expression ] ( ".." | "..=" ) [ Expression ]
                  | Expression ;

SizeofExpr      ::= "sizeof" "(" ( Type | Expression ) ")" ;
OffsetofExpr    ::= "offsetof" "(" Type "," Identifier ")" ;

TupleExpr       ::= "(" ")"
                  | "(" Expression "," ")"
                  | "(" Expression "," ExpressionList ")" ;

LambdaExpr      ::= [ "[" CaptureList "]" ] "(" [ ParamList ] ")" "->" ( Expression | Block ) ;
CaptureList     ::= CaptureItem { "," CaptureItem } ;
CaptureItem     ::= [ "new" | "&" ] ( Identifier | "this" ) ;

SwitchExpr      ::= "switch" Expression "{" { CaseClause } [ DefaultClause ] "}" ;
NewExpr         ::= "new" [ "(" Expression ")" ] Type "(" [ ArgumentList ] ")" ;

```
