# Annotations and type queries

Declare a custom annotation as its own type. The `targets` list limits where it can be applied. Without `targets`, the annotation can be applied to types, functions, methods, constructors, fields, variables, parameters, and annotation declarations.

```less
annotation Label targets(type, function) {
    string value;
    int priority = 0;
}

@Label(value = "inventory", priority = 2)
class GameItem {};

int main() {
    Label? label = GameItem::GetAnnotation<Label>();
    if label == null { return 1; }
    return label.priority;
}
```

Fields can be scalar or string types. Supply argument values and defaults as literals. `@Label("inventory")` sets `value`. The compiler checks required fields, argument names, target restrictions, and duplicate annotations. Declaration metadata is available through `--analyze-json`.

## Event handlers

```less
import std.event as event;

struct MoveEvent { int distance; };

@EventHandler
void handle(MoveEvent& event) {
    event.distance += 1;
}

int main() {
    MoveEvent event(0);
    EventHandler::Dispatch(event);
    return event.distance == 1 ? 0 : 1;
}
```

`Dispatch` also works with custom annotations. It calls handlers synchronously and matches the exact event type. A handler takes one argument, returns `void`, and has no generic parameters or `async`, `unsafe`, or `throws` modifiers. Dispatch visits the current module and its dependencies in module load order, then in declaration order within each module.

## Types and live instances

- `GameItem::Name()` and `ItemKind::Name()` return the declared class or enum name as a `string`. The result omits the module and generic arguments. `Box<int>::Name()` returns `"Box"`. A type alias returns its target's name. Inside a type loop, `T::Name()` returns the name of the concrete type for that iteration.
- `Type::HasAnnotation<A>()` checks whether a type has an annotation. `Type::GetAnnotation<A>()` returns its values as `A?`, or `null` if the annotation is absent.
- `Base::DerivedTypes()` returns class names from loaded modules. `for type T in Base::DerivedTypes()` expands the body for each concrete derived type. The compiler reports an error if this traversal encounters a generic type with unresolved arguments.
- `GameItem::Instances()` returns a global `InstanceHandle<GameItem>[]` snapshot of live instances of the class and its subclasses in the current build, across all threads and game worlds.

```less
for handle in GameItem::Instances() {
    if handle.alive() {
        unsafe handle.with((GameItem& item) -> { item.update(); });
    }
}
```

`alive()` checks whether the object is alive at the time of the call. `with()` rechecks the handle and requires the object's creation thread. Access through `with()` requires `unsafe` because ownership may have moved to another thread. The runtime rejects destruction during an active visit. Defer destruction until the visitor returns.

The compiler enables tracking when it encounters an `Instances()` query for a class. The registry currently excludes separately compiled modules across the C ABI and arbitrary DLLs.

The [item registry example](../examples/item_registry.les) constructs the types returned by `GameItem::DerivedTypes()`, stores their owners in a `GameItem[]`, and checks that the instance handles expire when the inventory is destroyed.
