# 12. Type queries, annotations, and live objects

[Previous](11-pointers-and-native-builds.md) · [Course index](../tutorial.md) · [Next](13-standard-library-and-games.md)

These features are available in the Windows SDK starting with 0.1.0-alpha.4.

## Query a declared type

`Type::Name()` returns the short declared name of a class or enum as `string`. For `Box<int>` the name is `"Box"`. An alias gives the original declaration's name. Use a module-qualified receiver such as `catalog.Item::Name()` for an imported class.

`Base::DerivedTypes()` reports derived classes from the loaded modules. A `for type` loop expands once per concrete type and can use `T()`, `T::Name()`, and compatible static methods. This is useful for known item definitions or command types.

Save as `type_queries.les`.

<!-- course-example: {"file": "type_queries.les", "stdout": "Sword\nPotion\nRarity\nFirst quantity: 2"} -->
```less
import std.console as console;

class Item {};
class Sword extends Item {};
class Potion extends Item {};
enum Rarity { Common, Rare };

var counts() {
    int[_] quantities = {2, 3};
    return quantities;
}

int first(int[_] quantities) { return quantities[0]; }

int main() {
    var quantities = counts();
    for (type T in Item::DerivedTypes()) {
        console.writeLine(T::Name());
    }
    console.writeLine(Rarity::Name());
    console.writeLine($"First quantity: {first(quantities)}");
    return 0;
}
```

It prints `Sword`, `Potion`, `Rarity`, and `First quantity: 2`. The `var` function return is resolved before native code generation. The fixed length of `quantities` is inferred from its initializer.

## Declare your own annotation

An annotation is a declared schema. It can have typed fields, defaults, and restrictions on where it may appear. Apply it with `@Name(...)`. Less validates target, arguments, and repeated application. An annotated function can be used as an event handler when it matches the dispatch contract.

Save as `annotation_lesson.les`.

<!-- course-example: {"file": "annotation_lesson.les", "stdout": "equipment\nSquares: 4"} -->
```less
import std.console as console;

annotation Category targets(type) {
    string value;
    int priority = 0;
}

annotation Listener targets(function) {}

@Category(value = "equipment", priority = 2)
class Sword {};

struct Moved { int squares; };

@Listener
void recordMove(Moved& event) {
    event.squares += 1;
}

int main() {
    Category? metadata = Sword::GetAnnotation<Category>();
    if metadata == null { return 1; }
    console.writeLine(metadata.value);
    Moved event(3);
    Listener::Dispatch(event);
    console.writeLine($"Squares: {event.squares}");
    return 0;
}
```

It prints `equipment` and `Squares: 4`. `HasAnnotation<A>()` is a boolean test. `GetAnnotation<A>()` returns a nullable metadata value. `Dispatch(event)` calls matching one-parameter handlers synchronously using the exact event type. A handler must be a safe, synchronous, nonthrowing `void` function with no generic parameters.

## Keep ownership separate from discovery

`Item::Instances()` returns weak handles to live instances of `Item` and its subclasses in the current build. The snapshot spans the process and all game worlds. Its handles do not extend object lifetime. Test a handle with `alive()`. Access through `unsafe handle.with(...)` rechecks the handle and runs the visitor on the object's creation thread. A separately compiled native library does not participate automatically.

To own polymorphic objects, use a collection such as `Item[]`. Inserting a movable `Sword` owner into it preserves the derived object and its virtual dispatch. Moving the owner makes the previous owner unavailable. Destruction through the base owner invokes the derived destructor. The [item registry example](../../examples/item_registry.les) combines these rules and checks that its snapshot expires after inventory destruction.

[Full reflection and annotation reference](../annotations-reflection.md) · [Owning class conversions](../conversions.md#class-upcasts-and-ownership)

## Practice

- Define an annotation for your own quest metadata, then read an optional field value from a class annotation.
- Enumerate the registered item types with `DerivedTypes()`. Create a subset of their instances, then compare the available types with the live instance count.
- Explain why a snapshot from before destruction can contain handles for which `alive()` now returns false.

---

[Previous](11-pointers-and-native-builds.md) · [Course index](../tutorial.md) · [Next](13-standard-library-and-games.md)
