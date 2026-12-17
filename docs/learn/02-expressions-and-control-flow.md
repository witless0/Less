# 02. Values, expressions, and control flow

[Previous](01-first-program.md) · [Course index](../tutorial.md) · [Next](03-text-and-nullability.md)

Save this as `score.les`.

<!-- course-example: {"file": "score.les", "stdout": "High score: 30"} -->
```less
import std.console as console;

int scoreFor(int level) {
    return level ^ 2;
}

int main() {
    const int levels = 4;
    var total = 0;
    for level in 1..=levels {
        total += scoreFor(level);
    }

    string label = total >= 25 ? "High score" : "Keep playing";
    if total > 0 {
        console.writeLine($"{label}: {total}");
    }
    return 0;
}
```

It prints `High score: 30`. Replace `1..=levels` with `1..levels` and predict the new result before running it.

| Syntax | Meaning |
| --- | --- |
| `int scoreFor(int level)` | A function with an explicit return type and a typed parameter |
| `var total = 0` | Infer the local variable's type from its initializer |
| `const int levels = 4` | Prevent assignment to the variable |
| `a..b` and `a..=b` | A range excluding or including its upper bound |
| `if condition { ... } else { ... }` | Branch on a condition |
| `condition ? yes : no` | Evaluate one branch and produce a value |
| `while condition { ... }` | Repeat while the condition holds |
| `for (int i = 0; i < n; i += 1) { ... }` | A loop with explicit initialization, condition, and step |
| `^` and `^^` | Exponentiation and bitwise XOR, respectively |
| `$"{label}: {total}"` | String interpolation |

Other common primitive types include `bool`, `float`, `double`, `usize` for sizes and indices, and fixed-width integers such as `i32` and `u64`. Use `value as string` for an explicit text conversion of a supported value. Keep parentheses around an individual conversion inside a larger expression when grouping matters.

**Try it.** Add `continue;` inside the range loop to skip level 2. Add a `break;` if the running total exceeds 20.
## Reading expressions precisely

An initializer gives a variable its first value. Assignment updates an existing variable. `count += 1` both reads and writes `count`. Prefer a separate statement when an increment and another read appear close together.

- `==` and `!=` compare values. `=` assigns a value.
- `&&` and `||` short-circuit, so a null check on the left can protect access on the right.
- `2 ^ 3 ^ 2` groups as `2 ^ (3 ^ 2)`. `-2 ^ 2` is `-(2 ^ 2)`.
- `&`, `|`, and `^^` combine integer bits, `<<` and `>>` shift them, and unary `~` flips them.
- Integers and floating-point values have distinct ranges and precision. Use `std.integer` when a check for overflow or division by zero should produce `null`.

For a loop, identify its loop variable, the stopping condition, and the effect of `break` or `continue` before adding work. An exclusive range `0..n` is convenient for zero-based indexing.

**Check your result.** The exclusive score range prints `Keep playing: 14`. If you skip level 2 in the original inclusive range, the running totals are 1, 10, and 26.

---

[Previous](01-first-program.md) · [Course index](../tutorial.md) · [Next](03-text-and-nullability.md)
