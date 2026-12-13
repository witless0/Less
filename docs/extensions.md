# Generic type extensions

An extension lets you call new methods on an existing type. It preserves the object's layout and leaves fields, constructors, virtual methods, and private or protected access to the original type. Inside the extension, `this` refers to the receiver. Declare or import the receiver type normally.

```less
extension<T> List<T> {
    void addTwice(T value) {
        this.add(value);
        this.add(value);
    }
};
```

This example assumes `List<T>` has a public `add(T)`. For `List<int>`, the receiver parameter `T` is inferred as `int`. `extension<T>` declares the generic parameter, and `List<T>` specifies the receiver type. `extension List<T>` does not implicitly declare `T`.

## Mutable and read-only receivers

`extension<T> List<T>` uses a mutable borrow. Use `extension<T> const List<T>` to allow calls through a read-only borrow. An ordinary `List<int> list` class parameter is read-only, while `&List<int> list` is mutable.

```less
extension<T> const Array<T> {
    const &T firstValue() { return this.at(0); }
};
```

The method requires a nonempty array. Put `const` on the receiver type. The extension borrows its receiver, and the usual ownership rules apply to its elements.

## Method type parameters

```less
extension<T> const Array<T> {
    U echo<U>(U value) { return value; }
};

Array<int> numbers;
int a = numbers.echo(7);
string b = numbers.echo<string>("hello");
```

The compiler infers `T` from the `Array<int>` receiver and `U` from the argument or explicit `<string>`. Type arguments on a call apply to the method's own parameters. Specify `U` explicitly if it appears only in the return type. Extension and method parameters must have different names to avoid shadowing.

## Specializations and overloading

You can specialize an extension for `List<int>` or for a nested form such as `Box<Array<T>>`. The compiler excludes extensions with incompatible receivers. If argument matches tie, the more specific extension wins. The compiler reports ambiguity when applicable specializations cannot be ordered.

Extension methods support overloads, default arguments, and `throws`. A member of the same name takes precedence. On a mutable receiver, a mutable overload takes precedence over an otherwise equivalent `const` overload. On a read-only receiver, only the `const` overload applies. A nullable receiver supports `?.` for value-returning calls and evaluates arguments only when present.

In extension signatures, `&this`, `const &this`, and `this*` refer to the receiver type with its generic arguments. Return explicitly, for example `&this borrow() { return this; }`. The implicit return of `this method()` applies to regular methods.

## Imports and editor support

To use an extension in another module, declare it with `export extension<T> ...` and import the whole module, for example `import collections.extras;`. Non-exported extensions are local to their module. Selective and transitive imports do not activate extension blocks.

VS Code substitutes receiver types in parameters and return values, filters specializations, and uses the compiler's selected signature for a complete call. In incomplete code, it can show an approximate match.

See `examples/generic_extensions.les` for a runnable example using `Array<T>`.

```powershell
.\build\lessc.exe examples\generic_extensions.les -I library -o build\generic_extensions.exe
.\build\generic_extensions.exe
```

An exit code of `0` means the example passed its checks.
