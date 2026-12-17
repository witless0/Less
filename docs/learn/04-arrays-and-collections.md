# 04. Arrays, slices, and collections

[Previous](03-text-and-nullability.md) · [Course index](../tutorial.md) · [Next](05-types-and-generics.md)

Save this as `inventory.les`.

<!-- course-example: {"file": "inventory.les", "stdout": "0: 4\n1: 8\n2: 16\nTail total: 24"} -->
```less
import std.console as console;

int main() {
    int[3] fixed = {4, 8, 12};
    int[] inventory = {fixed[0], fixed[1]};
    inventory.pushBack(16);

    int total = 0;
    {
        var tail = inventory[1..];
        for value in tail {
            total += value;
        }
    }

    for (index, value) in inventory {
        console.writeLine($"{index}: {value}");
    }
    console.writeLine($"Tail total: {total}");
    return 0;
}
```

The program prints three entries with values `4`, `8`, and `16`, then `Tail total: 24`.

| Form | Choose it when |
| --- | --- |
| `T[N]` | The length is fixed and part of the type |
| `T[]` | The array owns a resizable buffer |
| `T[..]` | A function or local variable needs a view of existing elements |
| `Array<T>` from `std.array` | You want the library container API, including `reserve` and `removeAt` |

Indices start at zero. The slice in the example borrows `inventory` and uses positions relative to its own start. Keep the owning array alive for as long as the slice is used. Resizing or removing elements can invalidate existing views, so finish using the view before changing the storage. [Array initializers](../array-initializers.md) · [Library arrays](../array.md)

**Try it.** Write `int sum(int[..] values)` and call it with `inventory[..]` and with the shorter slice. Predict both totals.
## Infer a fixed length from a list

`int[_] values = {2, 4, 6};` infers `int[3]`. An empty list or missing initializer is an error. `int[3] values = {};` explicitly declares three default-initialized elements. `int[] values = {};` declares an empty resizable array.

`var values = {2, 4, 6};` infers a dynamic `int[]`. Mixing compatible numeric types chooses a common element type. For example, `var samples = {2, 4.5};` infers `double[]`. An empty list needs an explicit element type.

A parameter `int[_] values` borrows a fixed array of any length. The compiler specializes the length at the call. `int[_]& values` allows updates. Use `int[..]` when the length is known at runtime or the caller wants to pass a slice of a dynamic array. Constant bounds violations can be diagnosed at compile time. Variable indices still use runtime checks.

## Select a container by access pattern

| Container | Suitable access pattern |
| --- | --- |
| Built-in `T[]` or `Array<T>` | Indexed access, sequential iteration, append, and compact storage |
| `List<T>` | Linking nodes and walking a sequential cursor |
| `Queue<T>` or `Deque<T>` | First-in-first-out or access at both ends |
| `HashMap<K,V>` or `OrderedMap<K,V>` | Key-based lookup or sorted traversal |
| `ObjectPool<T>` | Frequent reuse of object slots with checked handles |

Use `for (index, value) in elements` when you need both. The index counts from zero. The [collection protocol](../standard-library.md#iterating-user-defined-collections) explains how user-defined containers provide cursors or slices.

**Check your result.** The whole inventory totals 28. The slice beginning at index 1 totals 24.

---

[Previous](03-text-and-nullability.md) · [Course index](../tutorial.md) · [Next](05-types-and-generics.md)
