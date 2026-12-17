"""Native checks for deduced extents, annotation dispatch and live instances."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile

compiler = Path(sys.argv[1]).resolve()
repo = Path(__file__).resolve().parents[1]
library = repo / "library"

with tempfile.TemporaryDirectory(prefix="less reflection ") as directory:
    root = Path(directory)
    source = root / "main.les"
    output = root / "main.exe"

    def run(code, *flags, expected=0):
        source.write_text(code, encoding="utf-8")
        result = subprocess.run(
            [compiler, source, "-I", library, "-o", output, *flags],
            capture_output=True, cwd=root, timeout=90)
        assert result.returncode == expected, (result.returncode, result.stdout, result.stderr)
        return result

    run("""
int total(int[_] items) {
    int result = 0;
    for (var item in items) { result += item; }
    return result;
}
int forwarded(int[_] items) { return total(items); }
void clearFirst(int[_]& items) { items[0] = 0; }
int main() {
    int[_] small = {1, 2, 3};
    int[0x2] big = {4, 5};
    clearFirst(small);
    return forwarded(small) + total(big) + total({1, 2});
}
""", "--run", expected=17)
    print("PASS extent deduction, forwarding, mutation and contextual lists", flush=True)

    run("""
import std.event as event;
annotation Label targets(type) { string value; int priority = 2; }
@Label(value = "camera", priority = 3)
class Camera {};
struct Movement { int distance; };
@EventHandler
void onMovement(Movement& event) { event.distance += 7; }
@EventHandler
void onOther(int event) {}
int main() {
    Movement movement(0);
    EventHandler::Dispatch(movement);
    if !Camera::HasAnnotation<Label>() { return 99; }
    Label? label = Camera::GetAnnotation<Label>();
    if label == null { return 98; }
    return label.priority + movement.distance;
}
""", "--run", expected=10)
    analyzed = subprocess.run([compiler, source, "-I", library, "--analyze-json"],
                              capture_output=True, cwd=root, timeout=20)
    assert analyzed.returncode == 0, analyzed.stderr
    camera = next(symbol for symbol in json.loads(analyzed.stdout)["symbols"] if symbol["name"] == "Camera")
    assert camera["annotations"][0]["values"] == {"value": '"camera"', "priority": "3"}
    print("PASS custom typed annotations, reflection metadata and event dispatch", flush=True)

    (root / "markers.les").write_text("export annotation Listener targets(function) {}", encoding="utf-8")
    (root / "handlers.les").write_text("""
import markers as marker;
export struct Change { int count; };
@marker.Listener
void update(Change& event) { event.count += 7; }
""", encoding="utf-8")
    run("""
import handlers as handlers;
import markers as markers;
int main() {
    Change change(0);
    Listener::Dispatch(change);
    return change.count;
}
""", "--run", expected=7)
    print("PASS dispatch discovers handlers in imported modules", flush=True)

    run("""
class Item { int value = 1; };
class Rare extends Item { static int rank() { return 7; } };
class Epic extends Item { static int rank() { return 9; } };
int main() {
    InstanceHandle<Item>[] saved;
    Item first;
    {
        Rare second;
        Epic third;
        saved = Item::Instances();
        if saved.length() != 3 { return 90; }
        for entry in saved { unsafe entry.with((Item& item) -> { item.value += 1; }); }
        if first.value != 2 || second.value != 2 || third.value != 2 { return 91; }
    }
    if Item::Instances().length() != 1 || saved[1].alive() || saved[2].alive() { return 92; }
    if unsafe saved[1].with((Item& item) -> { item.value = 3; }) { return 93; }
    int total = 0;
    for type T in Item::DerivedTypes() { total += T::rank(); }
    return total;
}
""", "--run", expected=16)
    print("PASS global live instances, dead handles and compile-time type loops", flush=True)
    run("""
class Box<T> {};
int main() {
    Box<int> number;
    Box<string> text;
    return Box<int>::Instances().length() == 1 ? 77 : 90;
}
""", "--run", expected=77)
    (root / "items.les").write_text("""
export class Base {};
export class Extra extends Base {};
export enum ItemKind { Sword, Potion };
export Extra exportedGlobal;
""", encoding="utf-8")
    run("""
import items as catalog;
int main() {
    Base local;
    int count = 0;
    for type T in catalog.Base::DerivedTypes() {
        count += T::Instances().length() as int;
    }
    return catalog.Base::Instances().length() as int + count;
}
""", "--run", expected=3)
    run("""
import items as catalog;
class Box<T> {};
static class Registry {};
type ItemLabel = ItemKind;
int main() {
    string derived;
    for type T in catalog.Base::DerivedTypes() { derived = T::Name(); }
    string[] names = {catalog.Base::Name(), catalog.ItemKind::Name(), ItemLabel::Name(),
                      Registry::Name(), Box<int>::Name(), derived};
    if names[0] != "Base" || names[1] != "ItemKind" || names[2] != "ItemKind" ||
       names[3] != "Registry" || names[4] != "Box" || names[5] != "Extra" { return 91; }
    return 0;
}
""", "--run")
    run("""
int constructed = 0;
class Leaf {
    Leaf() { constructed = Leaf::Instances().length() as int; }
    ~Leaf() { constructed += Leaf::Instances().length() as int; }
};
int main() {
    { Leaf value; if Leaf::Instances().length() != 1 { return 90; } }
    return constructed;
}
""", "--run")

    registry = run((repo / "examples" / "item_registry.les").read_text(encoding="utf-8"), "--run")
    assert registry.stdout.decode().splitlines()[-3:] == [
        "Sword", "Potion", "Inventory released all live items."
    ], registry.stdout

    run("""
import std.list;
exception Missing {};
int deleted = 0;
class Base { virtual int value() const { return 0; } };
class Middle extends Base {};
class Child extends Middle {
    override int value() const { return 7; }
    ~Child() { deleted += 1; }
};
Base factory(bool fail) throws Missing {
    if fail { throw Missing(); }
    return Child();
}
int main() {
    catch(Missing error) { return 90; };
    Child first;
    Base? optional = first as Base;
    if optional == null || optional.value() != 7 { return 91; }
    List<Base> items;
    items.pushBack(Child());
    Base fromList = items.popBack();
    Base fromFactory = factory(false);
    fromFactory = Child();
    if deleted != 1 || fromList.value() + fromFactory.value() != 14 { return 92; }
    return 0;
}
""", "--run")

    inference = """
int main() {
    Counter counter(11);
    var result = forward(counter);
    return result == 11 && echo(7) == 7 ? 0 : 1;
}
var forward(Counter value) { return value.get(); }
var echo<T>(T value) { return value; }
struct Counter { int count; var get() const { return count; } };
"""
    run(inference, "--run")
    analyzed = run(inference, "--analyze-json")
    symbols = json.loads(analyzed.stdout)["symbols"]
    forward = next(s for s in symbols if s["name"] == "forward")
    assert forward["type"]["display"] == "int", forward

    print("PASS owning upcasts, derived destruction, and inferred return types", flush=True)

    run("""
class Base { virtual int score() const { return 0; } };
class Derived extends Base { override int score() const { return 7; } };
int read(Base? value) { return value == null ? 0 : value.score(); }
const Base?& choose(Derived value, bool useValue) {
    if useValue { return value; }
    return null;
}
const Base?& pass(Base? value) { return value; }
const Base& pick(Base left, Base right, bool first) {
    if first { return left; }
    return right;
}
const Base& forward(Base left, Base right) {
    var held = pick(left, right, false);
    return held;
}
var number(bool whole) { if whole { return 3; } return 4.5; }
var maybe(bool present) { if !present { return null; } return 7; }
int main() {
    Derived value;
    Derived? optional = Derived();
    Base?& borrowed = value;
    if read(value) != 7 || read(optional) != 7 || read(null) != 0 ||
       read(choose(value, true)) != 7 || read(choose(value, false)) != 0 ||
       borrowed == null || borrowed.score() != 7 { return 91; }
    borrowed = null;
    var absent = pass(null);
    if borrowed != null || absent != null { return 92; }
    var fallback = choose(value, false) ?? value;
    if fallback.score() != 7 || (choose(value, true)?.score() ?? 0) != 7 { return 94; }
    Base base;
    if forward(base, value).score() != 7 { return 95; }
    var values = {1, 2.5, 3};
    var rows = {{1, 2}, {3, 4}};
    var result = true ? maybe(true) : 9;
    if values[1] != 2.5 || rows[1][0] != 3 || number(false) != 4.5 ||
       result == null || result != 7 { return 93; }
    return 0;
}
""", "--run")

    run("""
int[..] choose(int[..] left, int[..] right, bool second) {
    var result = left;
    if second { result = right; }
    return result;
}
int[..] forward(int[..] first, int[..] other) { return choose(first, other, true); }
int main() {
    int[] a = {3};
    int[] b = {9};
    {
        var saved = forward(a[..], b[..]);
        if saved[0] != 9 { return 91; }
    }
    a.pushBack(4);
    var reassigned = a[..];
    reassigned = b[..];
    a.pushBack(5);
    return reassigned[0] == 9 ? 0 : 92;
}
""", "--run")

    for code, diagnostic in [
        ("int main(){ int[_] items; return 0; }", b"nonempty initializer"),
        ("int main(){ int[_] items={}; return 0; }", b"nonempty initializer"),
        ("int main(){ int[2] items; return items[2]; }", b"outside its extent"),
        ("int main(){ int[2] items; var view=items[0..=2]; return 0; }", b"slice is outside its extent"),
        ("int main(){ int[2] items; return items[1.0]; }", b"index must be an integer"),
        ("int main(){ const int value=1; value++; return 0; }", b"require writable storage"),
        ("int count(int[_] items){ return 0; } int main(){ int[] values; return count(values); }",
         b"no matching overload"),
        ("annotation A targets(type) {} @A int main(){ return 0; }", b"does not allow this target"),
        ("annotation A { int value; } @A(nope=1) int main(){ return 0; }", b"annotation argument"),
        ("@Missing int main(){ return 0; }", b"unknown annotation"),
        ("struct S {}; int main(){ S::Name(); return 0; }", b"Name requires a class or enum type"),
        ("class C {}; int main(){ C::Name(1); return 0; }", b"incorrect number of reflection query arguments"),
        ("class B {}; class D extends B {}; "
         "int main(){ D d; B b=d; D other=d; return 0; }", b"moved value"),
        ("class B {}; class D extends B {}; "
         "B reject(D d) { return d; }", b"an owning upcast requires a movable class owner"),
        ("class B {}; class D extends B {}; "
         "int main(){ B base; D child = base as D; return 0; }", b"invalid cast"),
        ("class B {}; class D extends B {}; "
         "int main(){ const B?& bad = D(); return 0; }", b"reference to a temporary object"),
        ("class B {}; class D extends B {}; "
         "int main(){ B?& bad = null; { D local; bad=local; } return 0; }", b"borrowed storage cannot outlive"),
        ("class B {}; int main(){ const B?& empty = null; var bad = empty ?? B(); return 0; }",
         b"fallback cannot borrow a temporary object"),
        ("int main(){ int[] a={1}; int[] b={2}; var v=a[..]; "
         "if true { v=b[..]; } b.pushBack(3); return v[0]; }", b"while borrowed"),
        ("int main(){ int[] a={1}; int[] b={2}; var v=a[..]; int n=0; "
         "while n<2 { b.pushBack(3); v=b[..]; n+=1; } return v[0]; }", b"while borrowed"),
        ("int main(){ var empty = {}; return 0; }", b"initializer list requires an explicit array type"),
        ("int main(){ var mixed = {7, \"text\"}; return 0; }", b"initializer elements have no common type"),
        ("class B {}; class D extends B {}; "
         "int main(){ D d; B b=d as B; D other=d; return 0; }", b"moved value"),
        ("var choose(bool condition){ if condition { return 1; } return \"wrong\"; }",
         b"incompatible inferred return types"),
        ("var choose(bool condition){ if condition { return 1; } }",
         b"return a value on every path"),
        ("var first(){ return second(); } var second(){ return first(); }",
         b"recursive return type inference"),
        ("var first(int value=first()){ return value; }", b"recursive return type inference"),
    ]:
        result = run(code, "--check", expected=1)
        assert diagnostic in result.stderr, result.stderr
    print("PASS inferred array and annotation diagnostics", flush=True)
    run("int main(){ int value=1; return value; }", "--check", "--deny-unsafe")
    restricted = run("int main(){ unsafe return 0; }", "--check", "--deny-unsafe", expected=1)
    assert b"unsafe is disabled" in restricted.stderr
