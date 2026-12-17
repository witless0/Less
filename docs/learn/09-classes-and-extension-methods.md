# 09. Class design, composition, and extension methods

[Previous](08-testing-and-diagnostics.md) · [Course index](../tutorial.md) · [Next](10-asynchronous-programming.md)

A class has a lifetime and an identity. Its public methods describe what callers can do with it. A field can stay private while a property exposes controlled reads or writes. An extension lets callers write method syntax for a type whose declaration lives elsewhere.

For a field whose type has no default constructor, initialize it at its declaration or at the start of the enclosing constructor. For example, `Game(int width) { window = Window(width, 480, "Game"); }` constructs a field declared as `Window window;`. Put required field assignments after an optional `super(...)`, in field declaration order.

## Choose how a method returns an object

| Return syntax | What the caller receives |
| --- | --- |
| `this` | A borrow of the same receiver. At the end of the body, Less can return it implicitly |
| `new this` | Ownership of an object of the declaring class. Return it explicitly |
| `T&` or `const T&` | An explicit borrow. The ordinary reference lifetime rules apply |
| `T` | The declared result type. For class values, returning ownership follows the move rules |

Save as `builders.les`.

<!-- course-example: {"file": "builders.les", "stdout": "10, 30"} -->
```less
import std.console as console;

class Counter {
    private int count;

    Counter(int initial) { count = initial; }

    int value { get -> count; }

    this increment(int delta) {
        count += delta;
    }

    new this increased(int delta) const {
        return new this(count + delta);
    }
};

int main() {
    Counter original(5);
    original.increment(2).increment(3);
    var changed = original.increased(20);
    console.writeLine($"{original.value}, {changed.value}");
    return 0;
}
```

It prints `10, 30`. The chained calls update `original`. The second method returns a different owned object while the original stays at 10. If an inherited method returns `this`, its static result type follows the declaring class. See [this return types](../this-return.md) for inheritance, covariant overrides, and error handling.

## Overload calls and operators

Overloads share a name and have different parameter lists. Less prefers exact argument types over conversions. An ambiguous call merits an explicit type or a clearer overload set. A return type alone does not distinguish overloads.

Save as `operators.les`.

<!-- course-example: {"file": "operators.les", "stdout": "Slot(10)\n12\nUnknown slot: 1"} -->
```less
import std.console as console;

exception UnknownSlot { int index; };

struct Slot {
    int value;

    int& operator[](int index) throws UnknownSlot {
        if index != 0 { throw UnknownSlot(index); }
        return value;
    }

    int operator()(int delta) const { return value + delta; }
    string operator as() { return $"Slot({value})"; }
};

int main() {
    Slot slot(4);
    try {
        slot[0] = 10;
        console.writeLine(slot as string);
        console.writeLine(slot(2) as string);
        slot[1] = 0;
    } catch (UnknownSlot error) {
        console.writeLine($"Unknown slot: {error.index}");
    }
    return 0;
}
```

It prints `Slot(10)`, `12`, and `Unknown slot: 1`. The indexing operator returns a reference, which makes `slot[0]` writable. A value-returning indexing operator permits reading only. `operator ()` makes the object callable. Less also supports arithmetic, comparison, shift, unary, and assignment overloads within the rules in the [operator guide](../overloads-and-conditionals.md).

## Compose behavior from fields

A `Player` can contain a `Movement` component. Write `delegate movement;` to expose its public methods on the player. Use `delegate movement.move as walk;` to expose one overload set with another name. Delegating methods checks access and conflicts. A delegated `this` return still borrows the component.

Inheritance is useful when the caller needs one interface for several implementations. A class uses `extends` for one base class. Declare a `virtual` method on the base and an `override` on the derived class. Static methods and fields belong to the type itself. A `static class` groups members that don't need an instance. A `static` local keeps state between calls.

Use an extension for related operations on a type you don't own. `extension<T> Array<T>` declares a generic receiver and `extension<T> const Array<T>` declares a read-only receiver. Extensions use `this` and ordinary borrow rules, introduce no per-instance fields, and are activated through the defining module's ordinary import. [Generic extensions](../extensions.md) · [Game composition](../game-development.md#composition-and-inheritance)

Save as `composition.les`.

<!-- course-example: {"file": "composition.les", "stdout": "Position: 5, moves: 1"} -->
```less
import std.console as console;

struct Movement {
    int x = 0;
    void move(int distance) { x += distance; }
    int position() const { return x; }
};

class Player {
    Movement movement;
    delegate movement;
};

static class Metrics {
    static int moves = 0;
    static void recordMove() { moves += 1; }
};

int main() {
    Player player;
    player.move(5);
    Metrics.recordMove();
    console.writeLine($"Position: {player.position()}, moves: {Metrics.moves}");
    return 0;
}
```

The result is `Position: 5, moves: 1`. A second player owns a separate `Movement` field, while both can update the shared `Metrics.moves`.

## Practice

1. Add a read-only `isZero()` method to the counter and try calling it from a parameter declared as `Counter counter`.
2. Make `Slot` translate to a second primitive type with another `operator as`. Convert a local slot explicitly to both types.
3. Add a second component that also defines `move`. Use a delegated alias to keep the two actions distinguishable.

<details>
<summary>Check your reasoning</summary>

A read-only parameter can use `isZero() const`. Select a conversion by writing its destination, for example `slot as int`. Give the delegated methods distinct visible names when the component overloads have the same signature.

</details>

---

[Previous](08-testing-and-diagnostics.md) · [Course index](../tutorial.md) · [Next](10-asynchronous-programming.md)
