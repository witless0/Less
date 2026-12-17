# 05. Structs, enums, generics, and functions

[Previous](04-arrays-and-collections.md) · [Course index](../tutorial.md) · [Next](06-ownership-and-borrowing.md)

Save this as `model.les`.

<!-- course-example: {"file": "model.les", "stdout": "Tile (3, 4) contains 10 coins."} -->
```less
import std.console as console;

struct Point<T> {
    T x;
    T y;
};

type GridPoint = Point<int>;

T identity<T>(T value) {
    return value;
}

enum Tile {
    Empty,
    Wall,
    Treasure(int coins)
};

int reward(Tile tile) {
    return switch tile {
        case Tile.Empty: 0;
        case Tile.Wall: 0;
        case Tile.Treasure(coins): coins;
    };
}

int main() {
    GridPoint location(3, 4);
    Tile tile = Tile.Treasure(identity(10));
    console.writeLine($"Tile ({location.x}, {location.y}) contains {reward(tile)} coins.");
    return 0;
}
```

It prints `Tile (3, 4) contains 10 coins.`. A struct groups fields into a value. `Point<T>` lets the field type vary, and `GridPoint` gives one specialization a shorter name. A call to `identity(10)` infers `T` from the argument. `identity<int>(10)` spells out the same specialization.

An enum can store a different payload for each variant. A `switch` expression returns a value and must cover the possible variants. The case `Tile.Treasure(coins)` introduces the payload name for that branch.

**Try it.** Add an `Enemy(int damage)` variant. Run `--check` before adding a case for it, then handle it by returning a negative reward.
## Functions, overloads, and lambdas

A declaration such as `int add(int lhs, int rhs)` describes the types a caller must pass and the type it gets back. A `void` function returns no value. Define a default argument on a trailing parameter when callers can omit it. Once one parameter has a default, all following parameters must have defaults.

`var twice = (int value) -> value * 2;` creates a lambda that can be called as `twice(6)`. Capture local variables only as long as they live. A callback stored for later may need an owned `new` capture. Less checks some escapes through annotations on library parameters such as `escapes`.

A tuple such as `(3, "sword")` groups values without giving the fields names. `pair.0` reads the first field. Use `(3,)` for a one-element tuple. Prefer a struct when field names carry meaning.

`var loadScores() { ... }` can infer the function result. Every value return must have a compatible type and all normal paths must return. Mixed numeric returns can promote to a common type, and `null` alongside a value can infer a nullable result. Recursive inference cycles, incompatible returns, and returning only `null` need a declared result type. [Inferred function returns](../overloads-and-conditionals.md#inferred-return-types)

**Check your result.** Adding `Enemy(int damage)` makes the original switch incomplete. Adding `case Tile.Enemy(damage): -damage;` covers the new variant.

---

[Previous](04-arrays-and-collections.md) · [Course index](../tutorial.md) · [Next](06-ownership-and-borrowing.md)
