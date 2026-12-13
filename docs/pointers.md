# Pointers in Less

`T*` holds the address of a `T`. It neither owns the storage nor extends the object's lifetime. On Windows x64, the address occupies eight bytes regardless of element size.

```text
int value = 10;
unsafe {
    int* pointer = &value;
    *pointer = 20;
}
# value == 20
```

In an unsafe context, `&value` takes a raw address and `*pointer` reads or writes the object at that address. A reference declaration with `&` denotes a borrow.

## Short forms of `unsafe`

Use an unsafe block or prefix one statement or expression.

```less
int value = 5;
int* pointer = unsafe &value;

unsafe *pointer = 7;
int result = unsafe *pointer;
usize address = unsafe pointer as usize;
unsafe writeValue(&value);
unsafe int* another = &value;
```

`unsafe writeValue(...)` assumes a function with a matching signature. A prefix at the start of a statement covers that statement, including its arguments, assignment, declaration, `return`, or control flow. For example, `unsafe return *pointer;` and `unsafe while *pointer < 7 { *pointer += 1; }` are valid.

Inside an expression, `unsafe` covers the following expression up to its delimiter. In `int total = unsafe *pointer + *(pointer + 1);`, it covers both dereferences. Parentheses can narrow it, as in `(unsafe *pointer) + ordinaryValue`. In `sum(unsafe &value, otherArgument)`, it ends at the comma.

A prefixed statement does not create a variable scope. A variable declared with `unsafe int* pointer = &value;` remains in scope afterward. Unsafe permission ends with the statement. Use `unsafe { ... }` to cover several statements.

See `examples/unsafe_prefix.les` for a complete example.

Pointer arithmetic counts elements rather than bytes.

```text
int[3] values = {10, 20, 30};
unsafe {
    int* first = &values[0];
    int second = *(first + 1); # 20, at an offset of sizeof(int) == 4 bytes.
    *(first + 1) = 99;
}
# values[1] == 99
```

A dereference requires a live, correctly aligned object of the proper type. Pointer arithmetic can produce an address within the array or one past the end. Dereferencing the one-past address is invalid. `T*` operations do not check bounds. Object destruction or buffer movement can invalidate a pointer.

The following forms have different ownership and access rules.

| Syntax | Meaning |
| --- | --- |
| `&int reference = value;` | Mutable borrow. Assignment through it modifies `value` |
| `const &int reference = value;` | Read-only borrow |
| `int* pointer` | Reassignable raw address used with unsafe operations or FFI |
| `int[..] view = values[..];` | Non-owning view with an address, length, and bounds checks |

References, arrays, and slices are the ordinary safe interfaces. Use raw pointers for FFI and low-level memory. Unsafe still requires valid addresses and lifetimes. For explicit allocation and release, see [std.memory](memory.md).

The console passes `string.data()` and its byte length at the native boundary. The synchronous call borrows the buffer and does not retain the pointer.

## Addresses, values, and sizes

In `int* p`, `p` holds the address and `*p` designates the object. On Windows x64, `sizeof(int)` is 4, and `sizeof(int*)` and `sizeof(usize)` are 8. Keep a separate length or end pointer for an array.

`*p = 20` changes the object, while `p = &other` changes the stored address. Copying a pointer creates an alias to the same object. In `&int reference = value`, a later `reference = 20` writes to `value`.

## Null pointers

```less
int* pointer = null;
if pointer == null {
    # There's no living object address right now.
}
```

Raw pointers can be set to and compared with `null`. Dereferencing null is invalid. Unsafe adds no null check. A non-null address can also become invalid after deallocation.

## Structs, classes, and `this*`

```less
struct Node {
    int value;
    this* next;
};

Node node;
unsafe {
    Node* pointer = &node;
    (*pointer).value = 7;
    (*pointer).next = null;
}
```

After dereferencing a pointer, use `(*pointer).next` to access a field. For a class instance owned by Less, `&node` in unsafe code gets the object's address. The owner still controls its lifetime. Never pass that address to `free`.

## Bytes and address conversions

`void*` represents an untyped address at an ABI boundary. Convert it to `byte*` or the relevant `T*` before arithmetic, since `void` has no element size. Pointer casts use `as` inside `unsafe` and keep the stored bytes in place.

```less
u32 value = 0x11223344;
unsafe {
    byte* bytes = (&value) as byte*;
    # On little-endian Windows x64, *bytes == 0x44.
    *bytes = 0xAA;
}
# value is now 0x112233AA.
```

Byte order depends on the platform. Define it explicitly for files and network protocols. A `byte*` to `int*` conversion cannot ensure alignment, the presence of an `int` object, or sufficient buffer size. Ordinary typed access requires the actual stored object type. Byte inspection has separate rules.

```less
unsafe {
    usize address = (&value) as usize;
    u32* restored = address as u32*;
}
```

Converting back is useful while the original object is alive and its address is unchanged. A numeric address alone confers no access to memory.

## Allocation and release

Use [std.memory](memory.md) for Less-managed raw storage and placement construction. C ABI calls are also available.

```less
extern "C" {
    void* malloc(usize bytes);
    void free(void* memory);
}
```

`examples/pointers_low_level.les` allocates space for four `int` values, checks for `null`, initializes each element, computes their sum, and frees the block. The allocation size is `count * sizeof(int)` bytes. For untrusted counts, check that multiplication fits in `usize`.

`malloc` does not initialize objects or call constructors. `free` does not run Less destructors. Free the original allocation once with its matching allocator. Stack addresses, interior pointers, and class-owned addresses cannot be passed to `free`. All aliases become invalid on release. [malloc](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/malloc?view=msvc-170) · [free](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/free?view=msvc-170)

`malloc` and `free` suit the primitive storage shown here. A generic `List<T>` may contain strings, class owners, or other nontrivial values. Construct each `T` before using it and destroy it before releasing its slot. Casting raw bytes to `ListNode<T>*` does not start an object's lifetime.

## Lifetimes and moving buffers

A local pointer remains valid while its target lives. Array operations that move a buffer, such as `push`, `insert`, `reserve`, and `resize`, can invalidate element pointers. String changes that reallocate the buffer can invalidate `string.data()`. Unsafe analysis does not track every dependency.

Every exit path after successful allocation must release the block or transfer responsibility for it. Include early `return` and error branches. Assigning `null` to a pointer does not release it.

## Windows ABI

`extern "C"` declarations must match the external signature. Less `long` is 64 bits, while Windows `LONG` is 32 bits. Less `bool` is one byte, while Windows `BOOL` is a 32-bit integer. Use `int` or `i32` for `LONG` and `BOOL`, `u32` for `DWORD`, `usize` for sizes and integer addresses, and a matching `T*` or `void*` for raw pointers. Check the actual API's names, sizes, signedness, fields, and calling convention. [Windows data types](https://learn.microsoft.com/en-us/windows/win32/winprog/windows-data-types)

## Current limits

Use `*(pointer + index)` and `(*pointer).field` for raw pointers. Raw pointer indexing and `pointer->field` are unsupported. General `T**`, function pointers, atomics, `volatile`, and inline assembly remain incomplete. Raw memory, lifetimes, and aliases are only partially checked. Complex Less types have no stable C ABI layout.
