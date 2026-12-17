# `std.array`: `Array<T>`

`Array<T>` is a Less library class wrapping one private built-in dynamic array `T[]`. It uses the underlying array's allocation and ownership rules. Built-in `T[]` and fixed `T[N]` remain available independently.

```less
import std.array as array;

int main() {
    Array<int> numbers;
    numbers.reserve(8).push(10).push(20).insert(1, 15);
    numbers[0] = 7;
    numbers.removeAt(2);

    int sum = 0;
    for value in numbers { sum += value; }
    return sum; # 22
}
```

## Operations

| Operation | Effect and result |
| --- | --- |
| `size()`, `length()` | Number of elements, `usize` |
| `capacity()` | Allocated capacity as `usize` |
| `isEmpty()` | `true` if there are no elements |
| `reserve(n)` | Ensures capacity of at least `n` and preserves the size |
| `resize(n)` | Changes the size and default-initializes new elements |
| `push(value)` | Appends an element |
| `insert(index, value)` | Inserts before `index`. An index equal to the size appends |
| `pop()` | Removes and returns the last element as `T` |
| `removeAt(index)` | Removes an element and shifts subsequent elements |
| `clear()` | Destroys all elements and retains allocated capacity |
| `setAt(index, value)` | Replaces an existing element |
| `at(index)`, `[index]` | Borrows an element. A const array gives a read-only reference |
| `values()` | Borrows a slice of the elements. A const array gives a read-only slice |

`reserve`, `resize`, `push`, `insert`, `removeAt`, `clear`, and `setAt` return `this` and can be chained. `pop()` returns the removed element.

An invalid index or `pop()` on an empty array reports a `Less runtime error` and exits with code 70, like a built-in array. These operations do not return nullable results or declare `throws`.

`reserve` preserves element count and does not shrink capacity. `resize` requires a default-constructible `T`, including an accessible zero-argument constructor for class elements. Use `clear`, `removeAt`, or `pop` to shrink arrays of other element types.

## Ownership and borrowing

Insertion moves class owners into the array. Strings and ordinary copyable struct values are passed to `push` and `insert` by value.

```less
class Item {
    int value;
    Item(int n) { value = n; }
};

int main() {
    Array<Item> items;
    Item item(7);
    items.push(item); # possession of the item moved
    var removed = items.pop(); # Ownership moved to removed
    return removed.value;
}
```

`removeAt`, `clear`, shrinking, and array destruction release removed objects. `pop` transfers ownership to the caller. Use `pop` to take a class owner out of the last slot. Indexing returns a borrow.

`var ref = items.at(index)` and `var ref = items[index]` keep a borrowed `&T`. A mutable borrow lets you change the element or its fields. For a copy of a simple value, write an explicit type, such as `int copy = numbers[0];`.

A tracked reference or slice of elements prevents storage-changing operations, including insertion, removal, clear, reserve, resize, and `setAt`. This also applies to calls through container aliases and structural mutations during iteration. Replacing a borrowed class element is rejected. A borrow of the container itself does not prevent mutation when there are no live element borrows.

```less
Array<int> numbers;
numbers.push(1);
{
    var ref = numbers.at(0);
    ref = 7;
    # numbers.push(9); is invalid while ref is in scope.
}
numbers.push(9); # now permitted
```

The checks cover part of lifetime analysis. References in user fields and mutations hidden behind calls remain limited. Bind a temporary `Array` to a local variable before retaining a view or iterating over it.

## Iteration and parameters

```less
int sum(Array<int> numbers) { # Read-only borrow.
    int result = 0;
    for (index, value) in numbers {
        result += value;
    }
    return result;
}

void append(&Array<int> numbers) { # Mutable borrow.
    numbers.push(42);
}
```

Iteration borrows each element through `values()` without copying the array. `Array<bool>` stores ordinary contiguous bool values and supports indexing, references, and slices. Nested wrappers such as `Array<Array<int>>` also work.

See [examples/array.les](../examples/array.les) for a runnable console example.
