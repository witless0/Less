# Explicit conversions with `as`

`expression as Type` performs an explicit conversion. `as` binds less tightly than arithmetic, so `a + b as string` converts the sum. Use parentheses to make grouping explicit.

## Built-in conversion to string

```text
string number = 42 as string;        # "42"
string negative = -17 as string;     # "-17"
string fraction = 1.25 as string;    # "1.25"
string flag = true as string;        # "true"
string character = 'A' as string;    # "A"

byte value = 65;
string byteNumber = value as string; # "65"
```

Integers are formatted in base 10. `bool` produces `"true"` or `"false"`. Floating-point formatting is locale-independent and uses a decimal point and a concise representation that round-trips. Configurable precision is currently unavailable.

`char` produces a one-byte string, including for a zero byte. Converting `byte`, `u8`, or `i8` prints its numeric value. Interpolation distinguishes `char` when its type is known to the compiler. Generic code in the backend may treat `char` and its `u8` alias alike.

`string as string` returns a string with the same bytes. Check for null before converting a nullable value. Arrays, tuples, pointers, and enums have no default text representation.

## User-defined conversion operators

The return type specifies the conversion target. The current object is the source, so the operator takes no parameters.

```text
class Player {
    int id;
    Player(int value) { id = value; }

    string operator as() { return $"Player #{id}"; }
    int operator as() { return id; }
};

Player player(7);
string description = player as string;
int identifier = player as int;
```

The following rules apply.

- Declare the operator inside a `class` or `struct` with no parameters or `static` modifier.
- The result must be a concrete value type. `void`, `var`, `type`, references, and raw pointers are invalid result types.
- You can declare several `operator as` overloads with distinct target types. `int` and `i32` count as the same target.
- Call the operator explicitly with `as`. Declaring it does not enable implicit assignment such as `string text = player;`.
- Conversion borrows the object and leaves ownership in place. The operator receives a read-only `this`, so it can also be called through a read-only borrow.
- Standard access, inheritance, and virtual override rules apply.
- Interpolation such as `$"{player}"` uses the same `string operator as()`.

User-defined conversions extend the original Less 1.7 grammar. See the text library for string-to-number parsing.

## Example with console and dynamic array

See `examples/conversions.les` for the complete example.

```powershell
.\build\lessc.exe examples\conversions.les -I library -o build\conversions.exe
.\build\conversions.exe
```
