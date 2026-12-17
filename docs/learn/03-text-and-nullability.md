# 03. Input, strings, and nullable values

[Previous](02-expressions-and-control-flow.md) · [Course index](../tutorial.md) · [Next](04-arrays-and-collections.md)

Save this as `read_level.les`.

<!-- course-example: {"file": "read_level.les", "stdin": "12\n", "stdout": "Enter a level:\nLevel: 12"} -->
```less
import std.console as console;
import std.text as text;

int main() {
    console.writeLine("Enter a level:");
    string line = console.read();
    int? level = line.parseInt();
    if level == null {
        console.writeLine("Expected a whole number.");
        return 1;
    }
    console.writeLine($"Level: {level}");
    return 0;
}
```

Input `12` prints `Level: 12`. Input `12x` prints `Expected a whole number.` and exits with status `1`.

`int?` represents an integer or `null`. The null check lets the success path use `level` as an integer. Use `line.parseInt() ?? 1` if missing or invalid input should select a default. The `std.text` import makes extension methods such as `parseInt` and `trim` available on strings.

`string` stores bytes, so byte lengths and byte offsets differ from the number of visible characters. Use `uString` from `std.unicode` when you need Unicode code-point operations. [Text processing](../text.md) · [Unicode and console I/O](../unicode.md)

**Try it.** Accept levels from 1 to 99. Give invalid text and out-of-range numbers different messages.
## Split, analyze, and modify text

A byte-string search such as `source.find(needle)` returns `usize?`. A result of zero means a match at the beginning. `null` means no match. Other read-only methods include `contains`, `startsWith`, `endsWith`, `split`, `trim`, and `replace`. Import `std.array` when working with the array returned by `split`.

Save as `text_lesson.les`.

<!-- course-example: {"file": "text_lesson.les", "stdout": "sword, SWORD, blue"} -->
```less
import std.console as console;
import std.text as text;
import std.array;

int main() {
    string label = "--sword--";
    string copy = label.substring(2, 5);
    label.cut(2, 5).makeUpper();
    var parts = "red,blue".split(",");
    console.writeLine($"{copy}, {label}, {parts[1]}");
    return 0;
}
```

It prints `sword, SWORD, blue`. `substring`, `copy`, `toUpper`, and `toLower` return independent strings. `cut`, `makeUpper`, and `makeLower` mutate a writable receiver and return a borrow of it. For a `const string`, use `substring` to get a separate result. `cut` currently has no const overload. `isUpper` and `isLower` classify Unicode case, and ASCII-specific predicates are available.

Ordinary `string` indices count bytes. Slice arbitrary bytes with care, since a byte range can cut through UTF-8. A `uString` validates or repairs UTF-8 and uses code-point indices. A code point is still smaller than some characters a reader sees, such as a letter followed by a combining accent.

---

[Previous](02-expressions-and-control-flow.md) · [Course index](../tutorial.md) · [Next](04-arrays-and-collections.md)
