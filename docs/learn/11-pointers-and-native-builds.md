# 11. Unsafe code, native libraries, and builds

[Previous](10-asynchronous-programming.md) · [Course index](../tutorial.md) · [Next](12-reflection-and-annotations.md)

References and slices describe access to existing values. A raw `T*` stores an address. Raw pointers do not own the storage, carry its length, or guarantee that an object is still alive. For ordinary data processing, use an array, slice, or reference so the compiler has information it can check.

## Mark a narrow unsafe boundary

Save as `unsafe_lesson.les`.

<!-- course-example: {"file": "unsafe_lesson.les", "stdout": "Speed: 0"} -->
```less
import std.console as console;

unsafe void reset(int* address) {
    unsafe *address = 0;
}

int main() {
    int speed = 7;
    unsafe reset(&speed);
    console.writeLine($"Speed: {speed}");
    return 0;
}
```

It prints `Speed: 0`. The function's `unsafe` modifier requires callers to acknowledge the contract. The body separately marks its pointer dereference as unsafe. Less also accepts `unsafe { ... }` for a block and `int value = unsafe *address;` for an expression. A leading `unsafe` can cover a whole statement, including arguments. [Pointer syntax and contracts](../pointers.md)

Pointer addition counts units of the pointed-to type. `p + 1` for `int*` steps by `sizeof(int)` bytes. Before dereferencing, check the address, alignment, element bounds, and lifetime. A pointer to an array element may become invalid after growth. The [memory guide](../memory.md) covers `allocate`, `construct`, `destroy`, and `dispose`, including the difference between allocating bytes and starting an object's lifetime.

## Call a native library

Use `extern "C"` for a matching C ABI declaration and `as native_symbol` to give the Less name a different spelling. Link its library or object with `--link`. At this boundary, verify the type widths, calling convention, and ownership rules from the native API. A pointer-bearing declaration normally needs an unsafe call site.

Less's own standard library uses explicit `extern "runtime.*"` declarations to access platform primitives. Runtime adapter names use `___` in current std sources. Application code normally uses the public names, such as `console.writeLine`. You can write your own library over those runtime primitives. [Runtime boundary](../standard-library.md#platform-bindings) · [C binding examples](../native-build.md#linking-c-libraries)

## Compile-time calculations and data layout

`comptime` functions perform work whose inputs are known at compilation. They cannot use a runtime input such as text read from the console. The current compiler lowers compile-time functions and expressions through its native backend.

Save as `compile_time.les`.

<!-- course-example: {"file": "compile_time.les", "stdout": "Capacity: 64"} -->
```less
import std.console as console;

comptime int square(int size) { return size * size; }

int main() {
    const int capacity = comptime square(8);
    console.writeLine($"Capacity: {capacity}");
    return 0;
}
```

For native layout inspection, `sizeof(T)` reports a size and `offsetof(T, field)` reports a field offset for a supported type. `packed struct` and `alignas(N)` affect layout. When defining a C ABI boundary, verify each field and the actual target ABI. Less classes and complex containers do not currently expose a stable C layout.

## Know what the compiler is checking

| Tool or flag | Use it for |
| --- | --- |
| `--check` | Check Less source and run backend validation without executing the program |
| `--analyze-json` | Get editor-oriented diagnostics and type information without launching GCC |
| `--emit-cpp FILE` | Inspect generated C++ for backend diagnostics |
| `--emit-ir FILE` | Inspect typed control flow and some ownership and error edges |
| `--llvm` and `--emit-llvm FILE` | Try the experimental scalar LLVM backend |
| `--incremental` and `--emit-build-info FILE` | Reuse native object files and inspect build timings |
| `--deny-unsafe` | Reject explicit unsafe declarations and contexts across loaded modules |

GCC is the general-purpose native backend. Scalar LLVM support is narrower. LLVM can recognize certain simple integer summation loops and compute an equivalent constant-time result while preserving the supported edge cases. This does not apply to arbitrary loops or every numeric type. See the [native build guide](../native-build.md) and [implementation status](../implementation-status.md).

## Practice

1. Remove `unsafe` from the call to `reset` and check the diagnostic.
2. Put the call and pointer assignment inside an unsafe block. Explain what must still be true of the pointer.
3. Emit C++ for the program and find the native function and the source file mapping.

---

[Previous](10-asynchronous-programming.md) · [Course index](../tutorial.md) · [Next](12-reflection-and-annotations.md)
