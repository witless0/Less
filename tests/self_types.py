"""Scoped nested records, generic shadowing and contextual self types."""
from concurrent.futures import ThreadPoolExecutor
import sys
from run import run_case

CASES = [
    ("nested_original", 'export class List<T> { private struct ListNode<T> { T value; ListNode<T>* next; }; }; int main() { List<int> list; return 0; }', 0),
    ("nested_captured_generic", 'class List<T> { private struct Node { T value; this* next; }; Node head; T read() const { return head.value; } }; int main() { List<int> list; return list.read(); }', 0),
    ("nested_own_generic", 'class List<T> { private struct Node<U> { U value; this* next; }; Node<T> head; T read() const { return head.value; } }; int main() { List<int> list; return list.read(); }', 0),
    ("nested_shadow_generic", 'class List<T> { private struct Node<T> { T value; this* next; }; Node<int> head; int read() const { return head.value; } }; int main() { List<string> list; return list.read(); }', 0),
    ("nested_same_name", 'class A { struct Node { int value=3; this* next; }; Node head; int read() { return head.value; } }; class B { struct Node { int value=4; this* next; }; Node head; int read() { return head.value; } }; int main() { A a; B b; return a.read()+b.read(); }', 7),
    ("nested_global_name", 'struct Node { int value=9; }; class A { private struct Node { int value=7; }; Node head; int read() { return head.value; } }; int main() { Node node; A a; return a.read()+node.value; }', 16),
    ("nested_sibling_forward", 'class A { struct First { Second* next; }; struct Second { First* next; }; First head; }; int main() { A a; return 0; }', 0),
    ("nested_recursive_depth", 'class A<T> { struct B<U> { struct C<V> { this* next; V value; }; C<int> node; }; B<int> node; }; int main() { A<string> a; return 0; }', 0),
    ("nested_constructor", 'class A { struct Node { int value; Node(int n) { value=n; } }; int read() { Node node(7); return node.value; } }; int main() { A a; return a.read(); }', 7),
    ("constructor_required_fields", 'struct Part { int value; Part(int n){value=n;} }; class Detail { int value; Detail(int n){value=n;} }; class Product { const Part first; Detail second; Product(int input){this.first=Part(input);second=Detail(input+2);} int read(){return first.value+second.value;} }; int main(){Product entry(3);return entry.read();}', 8),
    ("constructor_required_field_in_struct", 'struct Part<T> { T value; Part(T n){value=n;} }; struct Product { Part<int> item; Product(int n){item=Part<int>(n);} }; int main(){Product entry(7);return entry.item.value;}', 7),
    ("constructor_required_field_after_super", 'struct Part { int value; Part(int n){value=n;} }; class Base { int number; Base(int n){number=n;} }; class Child extends Base { Part item; Child(int n){super(n);item=Part(n+1);} }; int main(){Child child(4);return child.number+child.item.value;}', 9),
    ("constructor_copy_inherited_owner", 'class Part { int value; Part(int n){value=n;} }; class Base { Part item; Base(int n){item=Part(n);} int read(){return item.value;} }; class Child extends Base { int extra; Child(int n){super(n);extra=2;} }; int change(new Child child){child.item.value=9;return child.read()+child.extra;} int main(){Child child(7);int changed=change(child);return child.read()+changed;}', 18),
    ("constructor_required_field_missing", 'struct Part { Part(int n){} }; class Product { Part item; Product(){if true { item=Part(1); }} }; int main(){return 0;}', "initialize field 'item' at the start"),
    ("constructor_field_no_early_receiver", 'struct Part { Part(int n){} }; class Product { Part item; Product(){item=Part(get());} int get(){return 1;} }; int main(){return 0;}', "cannot use the partially constructed object"),
    ("constructor_field_no_receiver_capture", 'int evaluate<T>(T fn){return fn();} struct Part { Part(int n){} }; class Product { Part item; int value; Product(){item=Part(evaluate(() -> {return this.value;}));} }; int main(){return 0;}', "cannot use the partially constructed object"),
    ("self_pointer_struct", 'struct Node<T> { T value; this* next; }; int main() { Node<int> node; unsafe { node.next=&node; (*node.next).value=7; } return node.value; }', 7),
    ("self_pointer_class", 'class Node<T> { T value; this* next; }; int main() { Node<int> node; unsafe { node.next=&node; (*node.next).value=7; } return node.value; }', 7),
    ("self_pointer_constructor", 'class Node<T> { T value; this* next; Node(T n) { value=n; } }; int main() { Node<int> node(7); unsafe { node.next=&node; return (*node.next).value; } }', 7),
    ("self_reference_return", 'class Node<T> { T value; &this self() { return this; } }; int main() { Node<int> node; node.self().value=7; return node.value; }', 7),
    ("self_reference_field", 'class Node<T> { T value; &this self=this; }; int main() { Node<int> node; node.self.value=7; return node.value; }', 7),
    ("self_reference_field_copy", 'class Node<T> { T value; this& self=this; }; void change(new Node<int> node) { node.self.value=9; } int main() { Node<int> original; original.value=7; change(original); return original.value; }', 7),
    ("self_reference_local", 'class Node<T> { T value; this assignValue(T n) { &this alias=this; alias.value=n; } }; int main() { Node<int> node; node.assignValue(7); return node.value; }', 7),
    ("self_reference_parameter", 'class Node<T> { T value; void assign(&this other) { other.value=7; } }; int main() { Node<int> a; Node<int> b; a.assign(b); return b.value; }', 7),
    ("self_const_reference", 'class Node<T> { T value=7; const &this self() const { return this; } }; int main() { Node<int> node; return node.self().value; }', 7),
    ("self_pointer_return", 'class Node<T> { T value=7; this* pointer() { unsafe { return &this; } } }; int main() { Node<int> node; unsafe { return (*node.pointer()).value; } }', 7),
    ("self_nested_pointer", 'class A<T> { struct Node<T> { T value; this* next; }; int read() { Node<int> node; unsafe { node.next=&node; (*node.next).value=7; } return node.value; } }; int main() { A<string> a; return a.read(); }', 7),
    ("self_outside", 'int main() { this* node; return 0; }', 'class or struct context'),
    ("self_extra_generic", 'class Node<T> { this<int>* next; }; int main() { return 0; }', 'already includes'),
    ("nested_not_exported", 'class A { private struct Node { int value; }; }; int main() { Node node; return 0; }', "unknown type 'Node'"),
    ("nested_duplicate", 'class A { struct Node {}; struct Node {}; }; int main() { return 0; }', 'duplicate nested type'),
    ("self_wrong_generic", 'class Node<T> { void assign(&this other) {} }; int main() { Node<int> a; Node<string> b; a.assign(b); return 0; }', 'no matching overload'),
]

if __name__ == '__main__':
    passed = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, detail in pool.map(run_case, CASES):
            print(('PASS ' if ok else 'FAIL ') + name, flush=True)
            if detail: print(detail, flush=True)
            passed += ok
    print(f'{passed}/{len(CASES)} self/nested type checks passed')
    sys.exit(0 if passed == len(CASES) else 1)
