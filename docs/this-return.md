# Returning `this`

A `this` return type borrows and returns the method's original receiver. The object stays with its owner. This applies to class and struct methods, including generic types.

```less
class Counter {
    int value;

    this add(int amount) {
        value += amount;
    }

    this addPositive(int amount) {
        if amount <= 0 {
            return;
        }
        value += amount;
    }
};

int main() {
    Counter counter;
    counter.add(2).add(3).addPositive(-1);
    return counter.value; # 5
}
```

The compiler returns the receiver at the end of the method. Use `return;` or `return this;` for an early return. Other return expressions are invalid in this form.

## References and `const`

```less
var same = counter.add(1);
same.add(4); # Updates counter.
```

`same` borrows the original object and must remain within its lifetime. The compiler rejects moving or replacing the owner while a tracked borrow is in scope. It also rejects saving a reference to a temporary or returning a reference to a local object. Lifetime analysis remains partial.

A `const` method returns a read-only reference.

```less
class Item {
    int value;
    this identity() const {}
};
```

`identity()` can read fields but cannot modify them or call mutable methods.

## `this` as the current type

In fields, parameters, and local declarations, `this` names the current class or struct with its generic arguments. `this*` is a raw pointer, `&this` is a mutable reference, and `const &this` is a read-only reference. In `Node<T>` these mean `Node<T>*`, `&Node<T>`, and `const &Node<T>`.

```less
class Node<T> {
    T value;
    this* next;

    &this self() { return this; }

    void assign(&this other) {
        other.value = value;
    }
};
```

Return types `this*`, `&this`, `const &this`, and `this?` require an explicit return. For example, `&this self()` can return another reference of the appropriate type. The special implicit return applies to a bare `this method()`.

The type `this` is scoped to its class or struct. Nested types have their own `this`. Taking a raw address and dereferencing a pointer require `unsafe`. Ordinary borrowing remains available. Initialize a reference field immediately, for example `&this self = this;`. Analysis of reference field lifetimes is partial.

## Nested nodes

Nested classes and structs have their own scope and can refer to themselves and to surrounding generic parameters. A private list node can reuse `T` from the outer class.

```less
export class List<T> {
    private struct ListNode {
        T value;
        this* next;
    };
};
```

You may instead declare `ListNode<U>` with its own parameter and instantiate it as `ListNode<T>`. If you reuse `T` as the node's parameter name, the inner `T` shadows the outer one. Omit the inner parameter list to reuse the outer parameter directly. Declare the list as `List<int> list;`.

## Inheritance and errors

The declaring class determines the static reference type. If `Base` declares a `this` method inherited by `Derived`, calling it on a derived object returns a `Base` reference to that same object. An override in `Derived` can return a covariant `Derived` reference. Calling through a base reference still has static result type `Base`.

Interface methods and methods with `throws` can return `this`. Success returns the receiver. Errors follow the usual Less rules. A throwing method currently requires a named receiver. A call such as `(new Item()).identity()` is valid for a nonthrowing method as long as the borrow is used only within the expression.

To call a `this`-returning method on a nullable receiver, check for `null` and then call it through `.`. The `?.` form is currently unsupported.

Example: [examples/this_return.les](../examples/this_return.les).
## Owned results with `new this`

Use `new this` as a method or operator return type to transfer ownership of an object of the declaring class. Generic arguments retain their specialization. Construct the result, return it from another call, or move it out of an existing owner.

```less
class Counter {
    int value;

    Counter(int initial) { value = initial; }

    new this increased(int by) const {
        return new this(value + by);
    }

    new this operator+(Counter other) const {
        Counter result(value + other.value);
        return result;
    }
};
```

`new this` requires an explicit return of an owned object. The receiver and borrowed parameters cannot be returned as owners. An inherited method retains the declaring class as its return type. This also works in static factories of ordinary classes. Comparisons and assignments keep their usual result rules.

