# Array initializer lists

Write a comma-separated list in braces after `=`.

```text
int[3] fixed = {1, 2, 3};
int[] dynamic = {1, 2, 3};
string[] names = {"Alice", "Bob"};
bool[] flags = {true, false, true};
```

A dynamic array starts with one element per initializer. Use `push`, `pop`, and `resize` as usual after construction.

A fixed array can have fewer initializers than elements.

```text
int[5] values = {10, 20}; # [10, 20, 0, 0, 0]
```

The remaining elements are default-initialized, for example to `0` for numbers or `false` for `bool`. A user-defined element type must support default construction for any unfilled elements. Too many initializers for a fixed array is a compile-time error.

Empty lists and trailing commas are supported.

```text
int[] empty = {};
int[3] zeroes = {};
int[] values = {1, 2, 3,};
```

Initializer expressions are evaluated from left to right. If an expression returns an error, subsequent initializers are skipped.

```text
int[] values = {first(), second(), 3 + 4};
```

Nest initializer lists to create nested arrays.

```text
int[][] rows = {{1, 2}, {3, 4, 5}, {}};
int[3][2] grid = {{1, 2, 3}, {4, 5, 6}};
```

Type suffixes apply from left to right. `int[3][2]` is two arrays of three `int` values. Each fixed row is checked separately.

You can also assign a new list to an array or return a list from a function with an explicit array return type.

```text
int[] makeValues() { return {1, 2, 3}; }

int[] values = {1, 2};
values = {7, 8, 9};
```

The array type must be known. Inference for `var values = {1, 2, 3};` is currently unavailable. Initializer lists can be passed to parameters whose types the frontend knows. Overload resolution based on initializer contents remains limited.

A slice `T[..]` borrows storage, so `int[..] view = {1, 2, 3};` is invalid. Create an owning array and take a slice of it.

```text
int[] values = {1, 2, 3};
var view = values[..];
```

Putting an existing class owner into an initializer list moves it. The compiler rejects later use of that owner. Strings and structs follow their existing value-copying rules. Initializer lists extend the original Less 1.7 grammar.
