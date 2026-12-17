# Unicode strings and console I/O

`std.text` provides Unicode 17.0.0 case conversion but no case folding. `std.internal.utf8` provides shared encoding primitives. The public `std.unicode` API uses those primitives. [Text processing](text.md)

`library/std/unicode.les` implements Unicode logic in Less. `uString` owns valid UTF-8, while ordinary `string` can hold arbitrary bytes. Text operations count **code points**. A user-perceived character or screen column can span multiple code points. The example uses Cyrillic letters and an emoji to demonstrate this.

```text
import std.unicode as unicode;
import std.console as console;

uString text("Привет, мир! 🚀");
console.writeLine(text);
console.writeLine(text.byteCount());      # 26
console.writeLine(text.codePointCount()); # 14
```

## Encoding and validation

| Function | Behavior |
| --- | --- |
| `isScalar(u32 value)` | Checks `0..10FFFF`, excluding surrogates `D800..DFFF` |
| `decodeUTF8(string bytes, usize offset)` | Returns `DecodeResult { codePoint, nextByte, valid }` |
| `isValidUTF8(string bytes)` | Strictly validates the whole string |
| `encodeUTF8(u32 value)` | Encodes a scalar value and replaces invalid values with U+FFFD |
| `sanitizeUTF8(string bytes)` | Replaces malformed maximal subsequences with U+FFFD (`�`) |
| `countCodePoints(string bytes)` | Counts code points using the same replacement rules |
| `tryFromUTF8(string bytes)` | Returns `uString?`, with `null` for invalid UTF-8 |
| `isWhitespace(u32 value)` | Checks the Unicode 17.0 White_Space property |

The decoder checks continuation bytes, minimum encoding length, Unicode range, and surrogate exclusion. At or beyond the end, it returns `valid == false` and `nextByte == offset`. Otherwise it always advances.

## uString

`uString(string bytes = "")` repairs invalid input. Use `tryFromUTF8` for strict validation. The class follows the usual unique ownership rules. `as string` and `toUTF8()` return an owned byte copy.

| Method | Result |
| --- | --- |
| `byteCount() const` | Size in bytes |
| `codePointCount() const` | Number of code points |
| `empty() const` | Whether the string is empty |
| `equals(uString other) const` | Byte-for-byte equality without normalization |
| `codePointAt(index) const` | `u32?`, with `null` for an invalid index |
| `toCodePoints() const` | Owned `u32[]` |
| `substring(first, count) const` | `uString?`, with `null` for an invalid range |
| `appendUTF8(string bytes)` | Appends text after repairing invalid UTF-8 |
| `append(uString other)` | Appends text without moving the argument |
| `appendCodePoint(u32 value)` | Appends a valid code point or returns false without mutation |
| `insert(index, string bytes)` | Inserts repaired UTF-8 or returns false for an invalid index |
| `erase(first, count)` | Removes code points or returns false for an invalid range |
| `replace(index, u32 value)` | Replaces one code point, even if its encoded length differs |

`substring`, `insert`, `erase`, and `replace` preserve valid UTF-8. An empty range at the end is valid. Accessing an element at or after the end is invalid. Insertion, deletion, and locating a code point take O(n). `byteCount` is O(1). Grapheme segmentation, normalization, case folding, and locale-aware sorting are unavailable. For example, `e` plus a combining accent uses two code points.

Read-only methods include `find`, `contains`, `startsWith`, `endsWith`, `split`, `trim`, `replace(needle, replacement)`, `parseInt`, `parseFloat`, `parseDouble`, and `parseBool`. `find` returns a code-point offset. `split` returns `Array<uString>`, so import `std.array` to work with the result. The text replacement returns a new string. `replace(index, u32)` still mutates one code point. [Detailed text API](text.md)

`method(...) const` allows the method to be called through a read-only borrow.

## Console

`std.console` uses `std.unicode` to validate and repair text. The existing I/O functions support Unicode.

```text
console.write("Hello!");
console.writeLine(42);
console.writeLine(text);         # A uString or an object with string operator as().
string bytes = console.read();   # Valid UTF-8.
uString line = console.readUnicode();
```

`write` and `writeLine` return a boolean indicating success. They borrow string arguments and format other types with `as string`. `read` and `readUnicode` read through LF, strip the trailing CR of CRLF, and repair invalid UTF-8. They preserve a standalone CR inside the line. An empty result can mean an empty line or end of file. Use `eof()` and `inputError()` to distinguish stream states. Invalid UTF-8 is replaced with U+FFFD without reporting an I/O error.

Interactive Windows I/O uses `ReadConsoleW` and `WriteConsoleW`, converting between UTF-16 and UTF-8 without changing `chcp`. Redirected files and pipes use UTF-8 without a BOM. `include/less_console.hpp` provides the native boundary for programs that use console functions. Other platforms have a byte-oriented stdio fallback. Windows x64 is the primary tested platform.

```powershell
.\build\lessc.exe examples\unicode.les -I library -o build\unicode.exe
.\build\unicode.exe
```

## Tests and references

`tests/unicode.py` covers code points, editing, bounds, NUL, invalid UTF-8 against Python, and pipes. It also creates a hidden Windows console to exercise the Wide APIs, including a surrogate pair at a buffer boundary.

- [Unicode UTF-8 rules, section 3.9](https://www.unicode.org/versions/Unicode17.0.0/core-spec/chapter-3/)
- [Microsoft console I/O and redirected handles](https://learn.microsoft.com/en-us/windows/console/high-level-console-input-and-output-functions)
- [Unicode grapheme cluster rules](https://www.unicode.org/reports/tr29/)
