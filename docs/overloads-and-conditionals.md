# Overloads and conditional expressions

## Functions and methods

Declare functions with the same name and different parameter types.

```less
int size(int value) { return value; }
int size(string text) { return text.length() as int; }

int main() {
    return size(3) + size("Less"); # 7
}
```

Overloading applies to methods, static methods, generic functions, and extensions. For known types, Less selects a signature before native code generation. The selected signature determines the return type, parameter ownership or borrowing, and `throws` handling. A call with a complete argument list binds through a typed function or method pointer and preserves virtual dispatch.

The compiler first checks arity, defaults, explicit generic arguments, and reference binding. It then ranks each argument conversion.

1. Exact type match.
2. Numeric promotion, such as a small integer to `int` or `float` to `double`, or adding const to a pointer. Class conversions also consider distance to the base type.
3. Other implicit numeric conversions and binding `null` or a value to a nullable type.

A candidate wins if it is at least as good for every argument and better for at least one. On ties, mutable references win over const references where both bind, followed by non-generic functions over generic ones. A more specific generic shape such as `T[]` wins over bare `T`. A mutable receiver prefers a matching non-const method. User-defined conversions require explicit `as` and do not participate implicitly.

The compiler reports `ambiguous call` and lists signatures when no candidate wins. It reports `no matching overload` if none are viable. Defaults do not break ties.

```less
int pick(int x) { return x; }
int pick(int x, int y = 1) { return x + y; }
# pick(7) is ambiguous.
```

Overloads cannot differ only in return type, `throws`, parameter names, or defaults. Equivalent built-in types such as `int` and `i32` count as the same type. `extern "C"` cannot be overloaded. Once a parameter has a default, all following parameters must have defaults.

Free function lookup considers the current module and imported exports, including qualified calls. Local declarations hide imported overload sets of the same name. Derived declarations hide same-named base overloads under the current object model.

Dependent calls in generic bodies may be resolved at C++ instantiation. Contextual initializer lists and tuples do not support complex generic deduction. Lifetime checks for references remain partial.

## Inferred return types

Use a bare `var` return type on a Less function with a body. The compiler infers its concrete signature before code generation, so callers can appear before the definition. Returns must have a common type. Numeric returns can promote to a common type, and `null` paired with a compatible value produces a nullable result. Every normal exit from a value-returning function must return a value. A body with no value returns infers `void`.

```less
int main() { return count(); }
var count() { return 7; }
```

Use an explicit return type for recursive inference cycles, incompatible return types, or returns that do not determine a type, such as a function that only returns `null`. Async and external functions require an explicit result type. Normal ownership and lifetime checks apply to inferred returns.

## Generic function inference

Declare type parameters after the function name. At a call, the compiler infers them from arguments unless you specify the specialization explicitly.

A typed assignment or return can supply missing generic arguments when the call names a single candidate and its declared result exposes those parameters. For example, `int? value = absent();` infers `T = int` for `T? absent<T>()`. When several candidates are available, overload selection uses the arguments. A bare `null` contributes no type to inference.

```less
T createView<T>(T original) {
    return original;
}

int main() {
    int inferred = createView(3);
    int explicitType = createView<int>(4);
    return inferred + explicitType;
}
```

To return a reference to the original object, use reference types for the parameter and result.

```less
const T& createView<T>(const T& original) {
    return original;
}
```

## Operators

`operator()(…)` makes an object callable. `operator[](…)` accepts one or more indices, as in `matrix[x, y]`. A mutable `T&` result allows assignment through the operator or a regular method, for example `matrix.get(x, y) = value`.

Supported operators include unary `+`, `-`, `!`, `~`, binary arithmetic and bitwise operators, comparisons, shifts, assignment, and compound assignment. Overloading accounts for operand types and receiver constness. `&&`, `||`, `??`, and slicing retain built-in evaluation rules.

An overloaded operator can declare `throws E` or `throws (E, F)`. On a `const` method, `throws` follows `const`. Operator calls follow the usual typed-error rules.

```less
exception OutOfRange { int index; };

struct Slot {
    int value;
    int& operator[](int index) throws OutOfRange {
        if index != 0 { throw OutOfRange(index); }
        return value;
    }
};

int main() {
    Slot slot;
    try {
        slot[0] = 7;
        return slot[0];
    } catch (OutOfRange error) {
        return error.index;
    }
}
```

`operator ()` follows function-call rules. For a throwing conversion, declare `Target operator as() throws E` and call it with explicit `value as Target`. Perform the conversion in a separate statement before interpolating it.

## Conditional expression

```less
string message = count > 0 ? "Items available" : "Empty";
int maximum = a > b ? a : b;
int category = n < 0 ? -1 : n == 0 ? 0 : 1;
```

Write `condition ? value_if_true : value_if_false`. The condition is evaluated once and only the selected branch runs, including any effects or throwing calls. Nested conditional expressions associate to the right. The operator binds below `??` and logical operators and above assignment. The branches can contain assignments.

Branches need identical types, compatible numeric types, or a value and `null`. Numeric branches use a common arithmetic type. Pairing a value with `null` yields a nullable result. A null check narrows the selected branch.

```less
int value = object != null ? object.value : 0;
```

Move analysis conservatively counts owners from either branch as moved. A retained conditional borrow needs known storage. If its branches borrow different owners, the compiler tracks both potential sources.

Check for `null` explicitly before calling a method that returns a reference or `void`, uses `throws`, or takes an argument containing a throwing call. These cases are currently unsupported with `?.`.

See [examples/overloads.les](../examples/overloads.les) for the runnable example.

