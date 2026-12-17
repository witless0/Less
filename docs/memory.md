# Object storage and lifetimes with `std.memory`

```less
import std.memory as memory;
```

`std.memory` provides aligned allocation and operations that start and end object lifetimes. Its public interface is in `library/std/memory.les`. Construction and destruction use compiler and runtime support while retaining standard syntax for calls, generics, aliases, and `unsafe`.

## API

| Operation | Effect and result |
| --- | --- |
| `memory.sizeOf<T>()` | Object size in bytes as `usize` |
| `memory.alignmentOf<T>()` | Required alignment as `usize` |
| `memory.allocateBytes(bytes, alignment = 16)` | Returns `void*` to uninitialized storage |
| `memory.deallocateBytes(storage)` | Releases storage from this allocator |
| `memory.allocate<T>(count = 1)` | Returns `T*` to storage for `count` objects without constructing them |
| `memory.construct<T>(storage, args...)` | Constructs one object in existing storage and returns `T*` |
| `memory.destroy<T>(object, count = 1)` | Destroys live objects in reverse order and leaves storage allocated |
| `memory.deallocate<T>(storage)` | Releases storage without running destructors |
| `memory.create<T>(args...)` | Allocates storage, constructs one object, and returns `T*` |
| `memory.dispose<T>(object)` | Destroys one object and releases its storage |

All operations except `sizeOf` and `alignmentOf` require `unsafe`. `construct`, `destroy`, `deallocate`, and `dispose` can infer `T` from a `T*`. Supply `T` explicitly for `void*` or `null`. `construct` accepts a compatible mutable `T*` or `void*`. The compiler rejects a literal `null` for construction, and the runtime checks dynamically null pointers.

`args...` denotes compiler forwarding of constructor arguments. It does not introduce general variadic functions. Class arguments are borrowed or moved according to the signature, and `new` parameters receive a copy. Arguments evaluate left to right. Typed argument errors propagate before allocation.

Storage operations require a concrete object type without const, reference, pointer, nullable, or array suffixes. `Node<string>` and `Vec2f` are valid examples. Strings, arrays, and class owners can be fields. Where a slot for a standalone pointer would require `T**`, use a struct with a pointer field.

## One object

```less
int* pointer = unsafe memory.create<int>(7);
if pointer == null { return 1; }
int value = unsafe *pointer;
unsafe memory.dispose(pointer);
pointer = null;
```

`create<int>()` initializes to zero. For a class, construction invokes its constructor. `dispose` runs the destructor and destroys fields. A class `T*` addresses the object inside a Less owner. Avoid creating a second owner from that address or mixing allocator-managed storage with an object already owned by a class variable.

`create` and `allocate` return `null` if allocation fails. Less constructors do not yet support their own `throws` clauses. To move an ownership-bearing argument only after successful allocation, allocate first and construct in a separate step.

## A node with a nontrivial field

```less
struct Node<T> {
    T value;
    this* next;
};

Node<string>* slot = unsafe memory.allocate<Node<string>>();
if slot == null { return 1; }

unsafe memory.construct<Node<string>>(slot, "hello");
# Now value is a correctly created string, next is null.

unsafe memory.destroy(slot);
# There's no live Node, but the block still exists.
unsafe memory.deallocate(slot);
```

For a struct without a custom constructor, arguments initialize fields in order. This can directly initialize `value` with a class owner that has no default constructor. A custom constructor follows ordinary Less field initialization rules. Assignment in the body still requires properly initialized fields on entry.

A nested `ListNode` can remain private in `List<T>`. The caller still needs access to the constructor or aggregate fields. `unsafe` does not relax access restrictions.

## Multiple slots

```less
string* values = unsafe memory.allocate<string>(2);
if values == null { return 1; }
unsafe memory.construct<string>(values, "one");
unsafe memory.construct<string>(values + 1, "two");

unsafe memory.destroy(values, 2);
unsafe memory.deallocate(values);
```

`destroy(values, 2)` destroys the second element before the first. The count must match live objects. `dispose` handles one object and cannot infer a count from block size.

After destruction, you can construct another object of the same type in the same slot. Until then, fields are inaccessible. Track the count of initialized elements in a partially filled range.

## Alignment and errors

Alignment must be a nonzero power of two. Typed allocation obtains `alignmentOf<T>()` automatically, including `alignas(64)` and stronger alignments. The allocator stores the original address in a header, so the caller need not specify alignment again on release.

A zero size or count returns `null`. So does multiplication overflow when computing the allocation size. Invalid alignment, construction at a null address, and detected misalignment terminate with runtime diagnostic code 70.

`destroy(null)`, `dispose(null)`, `deallocate(null)`, and `deallocateBytes(null)` are no-ops. Provide `<T>` for untyped null in generic calls.

## Manual ownership contract

The caller tracks raw addresses and slot state. Provide enough storage, construct only in unused slots, destroy each object once, and avoid accessing released memory.

Pass `deallocate` and `deallocateBytes` the original address returned by this allocator. Interior pointers, stack addresses, regular class-owned addresses, and allocations from `malloc` or WinAPI require their own rules. You can use `construct` and `destroy` in a large enough and correctly aligned external buffer, then release it with its matching allocator.

On every path after allocation, destroy the live objects and release the block or transfer that responsibility to another owner. Aliases and raw pointers do not clean up automatically. Lifetime checks remain partial.

## Verified example

`examples/memory.les` demonstrates a node with an owning field, a destructor counter, and separate construction of `Vec2f`. The list module uses these operations in Less.

```powershell
.\build\lessc.exe examples\memory.les -I library -o build\memory.exe
.\build\memory.exe
```

An exit code of `0` means the example passed.

`library/std/memory.les` implements alignment and release. Layout queries and lifetime operations use compiler intrinsics. Create and dispose call the allocator written in Less. [Standard library architecture](standard-library.md)
