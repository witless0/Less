# Type aliases

```less
import std.vector;

export type Vec2f = Vector2<float>;
export type Vec3f = Vector3<float>;
```

An alias gives an existing type another name and preserves its identity and data representation.

```less
Vec2f position(3.0f, 4.0f);
Vector2<float> sameType = position;

Vec2f makePosition() { return Vec2f(3.0f, 4.0f); }
```

Use aliases in variables, fields, parameters, return types, generic arguments, and construction expressions. Pointer, reference, nullable, and array forms work, such as `Vec2f*`, `const &Vec2f`, and `Vec2f?`. Ownership follows the underlying type.

Declare the alias with `export` to import it from another module, including through a selective import.

```less
import { Vec2f } from math.types;
```

The `math.types` module imports the types it references. Consumers of `Vec2f` only need to import the alias.

Aliases can refer to other aliases and declarations that appear later. The compiler rejects cycles, unknown types, duplicate declarations, and name conflicts. An overload using an alias has the same signature as one written with the underlying type.

```less
type Index = usize;
type IntPointer = int*;
type Numbers = int[];
```

Aliases are declared at module scope. You can alias a concrete specialization, such as `type Vec2f = Vector2<float>;`. Generic aliases such as `type Vec<T> = Vector2<T>;` and pointers that would require more complex declarators remain unsupported.

VS Code shows aliases in completions and Outline, substitutes concrete types for members, and uses F12 to navigate to the alias declaration. Aliases also work with `std.memory`, for example `unsafe memory.create<Vec2f>(3.0f, 4.0f)`.
