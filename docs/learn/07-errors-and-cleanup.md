# 07. Typed errors and scope cleanup

[Previous](06-ownership-and-borrowing.md) · [Course index](../tutorial.md) · [Next](08-testing-and-diagnostics.md)

Save this as `damage.les`.

<!-- course-example: {"file": "damage.les", "stdout": "Invalid damage: -3\nCombat finished."} -->
```less
import std.console as console;

exception InvalidDamage { int amount; };

int applyDamage(int health, int amount) throws InvalidDamage {
    if amount < 0 { throw InvalidDamage(amount); }
    return health > amount ? health - amount : 0;
}

int main() {
    defer console.writeLine("Combat finished.");
    try {
        int health = applyDamage(20, -3);
        console.writeLine($"Health: {health}");
    } catch (InvalidDamage error) {
        console.writeLine($"Invalid damage: {error.amount}");
    }
    return 0;
}
```

The program prints `Invalid damage: -3` followed by `Combat finished.`. Change `-3` to `7` to run the success path.

A function declares an error type in `throws` and signals it with `throw`. Callers handle it with a matching `catch` or declare it in their own `throws` signature. Expected absence, such as a failed optional lookup, can be expressed with `T?`. Typed errors carry information about why an operation failed.

`defer` registers work for exit from the current block. Multiple defers run in reverse registration order. Use it for cleanup that should happen on normal exits, early returns, and error propagation. Abrupt termination can bypass it. [Errors and cleanup](../game-development.md#deferred-cleanup-and-errors)
## Choose where to handle an error

Use `throws Fault` for a single error and `throws (Fault, Missing)` for two. Handling one error does not consume unrelated error types. Catch matching uses the exact declared payload type.

- Wrap a particular operation with `try { ... } catch (Fault error) { ... }`.
- A scope-level handler written `catch (Fault error) { ... };` applies to subsequent statements in the scope.
- To propagate an error, include it in the surrounding function's `throws` clause.
- Overloaded operators can declare `throws` too. Indexing and conversion can therefore trigger the same handling rules as a regular call.
- An async function's errors are observed when awaiting or retrieving its task result.

A `defer` statement is useful for release logic close to the code that acquires a resource. The deferred code reads captured variables at cleanup time. Keep the order in mind if more than one deferred statement updates the same state.

**Try it.** Call `applyDamage` from a second function and give that function a matching `throws` clause. Handle the error only in `main`. Confirm that registering a second defer makes it run before the first.

---

[Previous](06-ownership-and-borrowing.md) · [Course index](../tutorial.md) · [Next](08-testing-and-diagnostics.md)
