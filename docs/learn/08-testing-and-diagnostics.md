# 08. Testing and compiler diagnostics

[Previous](07-errors-and-cleanup.md) · [Course index](../tutorial.md) · [Next](09-classes-and-extension-methods.md)

Save this as `damage_tests.les`.

<!-- course-example: {"file": "damage_tests.les", "mode": "test"} -->
```less
import std.testing as testing;

int remainingHealth(int health, int damage) {
    return health > damage ? health - damage : 0;
}

test "damage reduces health" {
    testing.expectEqual(remainingHealth(20, 7), 13);
}

test "health stops at zero" {
    testing.expectEqual(remainingHealth(20, 25), 0);
}
```

```powershell
.\build\lessc.exe test damage_tests.les -I library -o build\damage-tests.exe
```

The test command discovers test blocks from the loaded modules. Each test runs in its own process. A failing test yields a nonzero exit status. Normal builds omit test bodies.

**Try it.** Add a test for zero damage. Change the expected result and run the test command again to see how failures are reported.

## Read compiler diagnostics

| Diagnostic or symptom | What to check |
| --- | --- |
| Module could not be loaded | Verify the module name, source path, and `-I` directories. Check that the SDK includes its library |
| Unknown identifier | Check the spelling, scope, and whether the declaration is exported and imported |
| Type mismatch or ambiguous call | Check argument types, reference qualifiers, nullability, and overloads. Add an explicit conversion where it reflects your intent |
| Use of a moved value | Find the assignment, return, or owning collection insertion that transferred ownership. Use the new owner |
| Borrow or slice cannot escape | Keep the backing storage alive or return owned data |
| Native backend failed | Read the first diagnostic above the summary. Use `--emit-cpp build\example.cpp` when you need to inspect the generated C++ |

Use `--check` for a compile-time pass while editing. Run the program and its tests when you need to verify runtime behavior.
## Use editor diagnostics deliberately

On save, the VS Code extension can run a full `lessc --check`. When a compatible compiler provides live analysis, the editor also checks unsaved text and offers suggested fixes for some errors.

| Diagnostic | Typical repair |
| --- | --- |
| `S_UNHANDLED_ERROR` | Add a matching handler or declare propagation |
| `S_LIFETIME` | Return owned data or keep the owner in the caller |
| `S_BORROW_CONFLICT` | Open the related locations for the owner and tracked borrow, then limit or rebind the borrow before changing its storage |
| `S_UNSAFE_REQUIRED` | Check the operation's contract before marking a narrow unsafe boundary |
| `W_REDUNDANT_UNSAFE` | Remove an unsafe marker that serves no unsafe operation |
| `W_UNUSED_LOCAL` | Use the value, remove it, or prefix an intentionally unused name with `_` |
| `W_UNREACHABLE` | Remove or rearrange code after a path that already exits |
| `W_BLOCKING_TASK_GET` | Await the task in an async function instead of blocking its scheduler |

Press `Ctrl+.` to view available Quick Fixes. Read the resulting code, especially a generated error handler placeholder. For structured logs or tooling integration, consult the [semantic analysis and JSON API](../semantic-analysis.md).

---

[Previous](07-errors-and-cleanup.md) · [Course index](../tutorial.md) · [Next](09-classes-and-extension-methods.md)
