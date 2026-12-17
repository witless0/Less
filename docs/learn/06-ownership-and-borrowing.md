# 06. Ownership, borrows, and lifetimes

[Previous](05-types-and-generics.md) · [Course index](../tutorial.md) · [Next](07-errors-and-cleanup.md)

Save this as `ownership_lesson.les`.

<!-- course-example: {"file": "ownership_lesson.les", "stdout": "Health: 15"} -->
```less
import std.console as console;

class Player {
    private int health;

    Player(int initialHealth) {
        health = initialHealth;
    }

    int currentHealth() const {
        return health;
    }

    void heal(int amount) {
        health += amount;
    }
};

int healthOf(Player player) {
    return player.currentHealth();
}

void rest(Player& player) {
    player.heal(5);
}

int main() {
    Player player(10);
    rest(player);
    var saved = player;
    console.writeLine($"Health: {healthOf(saved)}");
    return 0;
}
```

It prints `Health: 15`. A class variable owns its instance. Passing `saved` to `healthOf` borrows it for reading. `Player&` lets `rest` update the existing instance. `var saved = player` moves ownership to `saved`. The object is destroyed when its owner leaves scope.

The default read-only parameter rule applies to concrete class, struct, and string parameters. Primitive parameters such as `int amount` are passed by value. Use a `const` method for operations that only inspect the receiver. A local struct variable normally stores a value. See [the ownership and parameter rules](../foundation.md#numbers-and-ownership) for details, including how `new T` requests a copy.

**Try it.** Insert `player.heal(1);` after `var saved = player;` and check the diagnostic. Remove that line and call `saved.heal(1);`. Then change `rest` to take `Player player` and identify why the mutable call is rejected.
## Struct parameters borrow by default too

The parameter default depends on where the type appears. A local declaration like `Point point(3, 4);` creates a struct value. A parameter declared `Point point` borrows that value for reading, just as `Player player` borrows a class. These syntax rules do not copy the argument at the call site.

| Parameter | Effect |
| --- | --- |
| `Point point` or `const Point& point` | Read-only borrow of the original struct |
| `Point& point` | Mutable borrow of the original struct |
| `new Point point` | A separate copy local to the function |
| `int count` | A primitive value parameter |

Save as `struct_borrowing.les`.

<!-- course-example: {"file": "struct_borrowing.les", "stdout": "4, 104"} -->
```less
import std.console as console;

struct Point { int x; int y; };

int readX(Point point) { return point.x; }

void advance(Point& point) { point.x += 1; }

int preview(new Point point) {
    point.x += 100;
    return point.x;
}

int main() {
    Point position(3, 4);
    advance(position);
    int copied = preview(position);
    console.writeLine($"{readX(position)}, {copied}");
    return 0;
}
```

The result is `4, 104`. Changing `advance` to take `Point point` makes its assignment invalid because the borrow is read-only. Writing `new Point` in `preview` allows changes to a copy and leaves the original at 4.

The default applies to concrete named struct and class types, including a form such as `Point<int>`. An unconstrained generic parameter written simply `T value` uses the generic value-passing rules. Write `const T&` or `T&` when your generic function should explicitly borrow. Primitive types and built-in collections also follow their own parameter rules. [Detailed parameter rules](../foundation.md#numbers-and-ownership)

## Keep borrowed values within the owner's lifetime

A borrow can read or mutate an object without owning it. An array slice similarly refers to existing storage. Avoid returning a reference to a local, saving a borrow of a temporary, and resizing an array while a live slice refers to it. Less diagnoses some of these situations statically. Complex aliases and stored reference fields still require care.

Owning classes are released deterministically when their owners leave scope. If a derived owner is inserted into `Base[]` or returned as `Base`, ownership transfers and the derived destructor still runs. A borrow of the derived object cannot be upgraded into a base owner. [Owning class conversions](../conversions.md#class-upcasts-and-ownership)

`Base?` as a function parameter can borrow a derived object or accept `null`. After a null check, virtual methods reach the derived object without copying it. A slice can keep several owners borrowed if it can originate from any of them. For a local `var view = values[..]`, read `view[0]` into a value before calling `values.pushBack(4)`. Resizing can proceed once the view and its aliases have no later use. Reads from `defer` can keep the borrow active until the block exits.

---

[Previous](05-types-and-generics.md) · [Course index](../tutorial.md) · [Next](07-errors-and-cleanup.md)
