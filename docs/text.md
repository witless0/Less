# Text search, editing, and parsing

Import the modules needed by the examples.

```less
import std.text as text;
import std.array;   # Array<string> and Array<uString> for split results
import std.unicode as unicode; # Required for uString.
```

`std.text` provides free functions and read-only extension methods for `string`. Both forms have the same behavior.

```less
string source = "  one,two,,three  ";
string cleaned = trim(source);
string alsoCleaned = source.trim();

Array<string> parts = cleaned.split(",", false);
usize? position = cleaned.find("three");
string changed = cleaned.replace("two", "TWO");
```

Functions borrow string arguments. `split`, `trim`, and `replace` return owned values and leave the source intact. Split parts do not borrow source storage.

## Search for `string`

| Function | Method | The result |
| --- | --- | --- |
| `find(source, needle, start = 0)` | `source.find(needle, start = 0)` | `usize?` with the first match or `null` |
| `contains(source, needle)` | `source.contains(needle)` | `bool` |
| `startsWith(source, prefix)` | `source.startsWith(prefix)` | `bool` |
| `endsWith(source, suffix)` | `source.endsWith(suffix)` | `bool` |

Indices and `start` are byte offsets. Searches are case-sensitive and accept arbitrary bytes, including NUL and invalid UTF-8. `find` uses KMP, with O(n + m) time and O(m) auxiliary space.

An empty needle matches at `start` if `start <= source.length()`. A start after the end returns `null`. An empty prefix or suffix matches every string. A nonempty needle cannot match after the end.

```less
usize? found = "abcabc".find("bc", 2); # 4
bool yes = "abc".contains("");         # true
```

## `split`, `trim`, `replace`

| Function | The result |
| --- | --- |
| `split(source, delimiter, keepEmpty = true)` | `Array<string>` |
| `trim(source)` | `string` |
| `replace(source, needle, replacement)` | `string` |

Call these as methods with `source.split(...)`, `source.trim()`, and `source.replace(...)`.

`split` treats the delimiter as a literal byte sequence. It finds nonoverlapping matches from left to right and keeps empty parts by default.

```less
Array<string> a = ",a,,b,".split(",");        # ["", "a", "", "b", ""]
Array<string> b = ",a,,b,".split(",", false); # ["a", "b"]
```

An empty source returns one empty part with `keepEmpty = true` and no parts with `false`. An empty delimiter returns the entire source as one part, except that an empty source with `keepEmpty = false` still returns an empty array.

`string.trim()` removes leading and trailing ASCII whitespace (`09..0D` and `20`). It preserves interior whitespace, NUL, and Unicode whitespace such as NBSP. Use `uString.trim()` for Unicode whitespace.

`replace` replaces nonoverlapping matches without rescanning inserted text. An empty replacement removes matches. An empty needle leaves the source unchanged.

```less
string a = "aaaaa".replace("aa", "X"); # "XXa"
string b = "a".replace("a", "aa");     # "aa", with no recursive replacement
string c = "abc".replace("", "X");    # "abc"
```

Byte operations leave encoding untouched. A one-byte needle can match part of a multibyte character. Use `uString` for code-point operations.

## Unicode

`uString` provides const methods with the same names. `find` takes its start and returns its result in **code points**.

```less
uString source("a🚀б🚀");
usize? first = source.find("🚀");     # 1
usize? next = source.find("🚀", 2);   # 3
```

`find`, `contains`, `startsWith`, `endsWith`, and `split` accept a `string` or `uString` needle. `split` returns `Array<uString>` with the same empty-part rules. `replace` takes two `string` arguments or two `uString` arguments and returns a new `uString`. Convert one argument with `toUTF8()` to use the byte-string overload.

```less
Array<uString> words = source.split("🚀", false);
uString changed = source.replace("🚀", "мир");
uString cleaned = source.trim();
```

`sanitizeUTF8` replaces malformed maximal subsequences in byte-string needles and replacements with U+FFFD. Results remain valid UTF-8. The API does not normalize, search by grapheme, or compare case-insensitively.

`uString.trim()` uses the 25 code points with the [Unicode 17.0 White_Space property](https://www.unicode.org/Public/17.0.0/ucd/PropList.txt). U+200B and U+FEFF stay in the result. `std.unicode.isWhitespace(u32)` checks one value.

`replace(index, u32)` mutates one code point in place and returns `bool`. `replace(needle, replacement)` returns a separate string.

## Parsing numbers and booleans

| Free function | Method on `string` and `uString` | Result |
| --- | --- | --- |
| `parseInt(source)` | `source.parseInt()` | `int?`, signed 32-bit |
| `parseFloat(source)` | `source.parseFloat()` | `float?`, binary32 |
| `parseDouble(source)` | `source.parseDouble()` | `double?`, binary64 |
| `parseBool(source)` | `source.parseBool()` | `bool?` |

All parsers trim ASCII whitespace and require the remaining input to match the entire format. They reject `"12x"`, embedded NUL, internal spaces, and non-ASCII digits. Invalid input returns `null`.

`parseInt` accepts decimal digits with one optional leading `+` or `-`. The range is `-2147483648` to `2147483647`, with overflow checked before arithmetic. Leading zeros are allowed. Hexadecimal, binary, underscores, fractions, and exponents are rejected.

`parseFloat` and `parseDouble` accept decimal forms such as `1`, `1.`, `.5`, `-0.5`, and `+1.25e-2`. The decimal point is locale-independent. NaN, infinity, hex floats, overflow, and underflow outside the representable range return `null`. Representable subnormals and negative zero are preserved. A small native binding uses `std::from_chars` to round and check each floating-point type independently.

`parseBool` accepts `true` or `false` regardless of ASCII case. It rejects `1`, `0`, `yes`, `no`, and other words. A valid `false` is distinct from `null`.

```less
int? number = parseInt(" -42 ");         # -42
float? fraction = "1.25".parseFloat();  # 1.25
double? exponent = parseDouble("+1e2"); # 100
bool? enabled = parseBool("FALSE");     # false
int? invalid = parseInt("2147483648"); # null
```

Use `uString.trim()` first to accept surrounding Unicode whitespace.

```less
uString input("　42　");
int? result = input.trim().parseInt(); # 42
```

The following example parses console input.

```less
import std.text as text;
import std.console as console;

int main() {
    int? number = console.read().parseInt();
    if number != null {
        console.writeLine(number);
    } else {
        console.writeLine("Enter a whole number in the int range");
    }
    return 0;
}
```

## Substrings, copies, and mutating methods

Import `std.text` to use these methods. Read-only methods work on literals, ordinary strings, and `const string` values. Methods that mutate require a mutable lvalue. An ordinary `string source` parameter borrows for reading. Use `&string source` to permit mutation.

| Method | Result | Source |
| --- | --- | --- |
| `substring(start, count)` | New `string` | Preserved |
| `substring(start)` | New `string` from `start` to the end | Preserved |
| `copy()` | Independent `string` | Preserved |
| `cut(start, count)` or `cut(start)` | `&string` to the receiver | Replaced with the selected substring |
| `toUpper()` or `toLower()` | New `string` | Preserved |
| `makeUpper()` or `makeLower()` | `&string` to the receiver | Updated in place |
| `isUpper()` or `isLower()` | `bool` | Preserved |
| `isUpperASCII()` or `isLowerASCII()` | `bool` | Preserved |

All methods are also available as free functions taking the source first. Mutating forms accept `&string`. Use `substring` for a copy from a const receiver, since `cut` has no const overload. Declare the result of `substring`, `copy`, `toUpper`, or `toLower` const if you need a read-only value.

```less
string source = "abcdef";
string part = source.substring(1, 3); # bcd; source == abcdef
source.cut(1, 3).makeUpper();         # source == BCD

const string original = "Straße";
string upper = original.toUpper();   # STRASSE, with original preserved
```

`substring` and `cut` use byte offsets, as `find` does. An empty range at the end is allowed. If `start > length` or `count > length - start`, the runtime reports an error and exits with code 70. Counts are never clamped. For code-point ranges, use `uString.substring`, which returns `uString?`. A byte substring may split a UTF-8 sequence, which ordinary `string` permits.

`cut`, `makeUpper`, and `makeLower` borrow the original string as their result. A retained reference requires a live owner. Mutation can invalidate existing byte slices. Compiler lifetime checks remain partial.

## Unicode case handling

`isUpper` and `isLower` use Unicode 17.0 properties Uppercase, Lowercase, and Cased. At least one cased code point is required, and all cased code points must match the requested case. Digits, spaces, and uncased emoji are ignored. `"ABC123!".isUpper()` is true. `"123".isUpper()` and `"".isLower()` are false. The titlecase letter `ǅ` satisfies neither check.

ASCII variants accept only bytes 00..7F and require at least one letter in the requested case. A non-ASCII byte makes the result false.

Conversions use full, locale-independent Unicode case mappings, for example ß → SS, ﬃ → FFI, and İ → i followed by U+0307. Greek Σ uses the final sigma rule based on original context. Normalization, case folding, and locale-specific Turkish or Lithuanian rules are outside this API.

Unicode case predicates return false on invalid UTF-8. Copying and mutating case conversions issue a runtime diagnostic instead of repairing it. A mutating conversion computes the result before assigning it to the receiver.

`std.internal.utf8` contains shared UTF-8 primitives. `std.internal.unicode_case` tables come from UnicodeData.txt, SpecialCasing.txt, and DerivedCoreProperties.txt for Unicode 17.0.0. The generator `tools/generate_unicode_case.py` verifies SHA-256 against `tools/unicode-17.0.0-sha256.json`. Use `py -3 tools/generate_unicode_case.py --download` to regenerate and `py -3 tools/generate_unicode_case.py --check` to verify.

Normal builds use the checked-in tables and need neither network access nor Python. Unicode License V3 is in THIRD_PARTY_NOTICES.md. [Unicode UCD 17.0](https://www.unicode.org/Public/17.0.0/ucd/) · [SpecialCasing](https://www.unicode.org/Public/17.0.0/ucd/SpecialCasing.txt)

`tests/string_extensions.py` checks copying, references, const behavior, bounds, Unicode 17 data, and malformed UTF-8. Use `find` and `contains` for searching. There is no regex `match` API. [Runnable example](../examples/string_extensions.les).

## Implementation and tests

`library/std/text.les` contains the text algorithms and integer and boolean parsers. `library/std/unicode.les` contains Unicode methods. `include/less_text.hpp` provides native floating-point conversion and is copied with the runtime headers.

`tests/text_ops.py` checks byte behavior against Python and covers empty strings, needles and delimiters, NUL, Unicode whitespace, UTF-8 repair, numeric limits and rounding, console input, and EOF. [Runnable example](../examples/text.les).
