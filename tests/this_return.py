"""Focused tests for identity-preserving implicit this returns."""
from concurrent.futures import ThreadPoolExecutor
import sys
from run import run_case

CASES = [
    ("owned_this_method", "class P { int x; P(int n){x=n;} new this added(int n) const {return new this(x+n);} }; int main(){P p(2);var q=p.added(5);return p.x==2?q.x:99;}", 7),
    ("owned_this_local", "class P { int x; P(int n){x=n;} static new this make(int n){P p(n);return p;} }; int main(){var p=P.make(7);return p.x;}", 7),
    ("owned_this_operator", "class P { int x; P(int n){x=n;} new this operator+(P p) const {return new this(x+p.x);} }; int main(){P p(3);P q(4);var r=p+q;return r.x;}", 7),
    ("owned_this_unary_index", "class P { int x; P(int n){x=n;} new this operator-() const {return new this(-x);} new this operator[](int i) const {return new this(x+i);} }; int main(){P p(-4);P q=-p;P r=q[3];return r.x;}", 7),
    ("owned_this_generic", "class Box<T> {T v;Box(T x){v=x;}new this replace(T x) {return new this(x);} }; int main(){Box<int> p(3);var q=p.replace(7);return q.v;}", 7),
    ("owned_this_borrow", "class P { new this bad(P other){ return other; } }; int main(){return 0;}", "must return an owned object"),
    ("owned_this_receiver", "class P { new this bad(){ return this; } }; int main(){return 0;}", "must return an owned object"),
    ("owned_this_global", "new this f(){return;} int main(){return 0;}", "class member"),
    ("owned_this_struct", "struct S {new this dup(){return S();}}; int main(){return 0;}", "class type"),
    ("owned_this_void_return", "class P {new this bad(){return;}}; int main(){return 0;}", "must return a value"),
    ("this_nullable_call", "class P { this identity() {} }; int main() { P? p=null; p?.identity(); return 0; }", "use a null check"),
    ("this_chain", "class P { int x; this assign(int n) { x=n; } this add(int n) { x+=n; } }; int main() { P p; return p.assign(3).add(4).x; }", 7),
    ("this_identity", "int drops=0; class P { int x; ~P() { drops+=1; } this assign(int n) { x=n; } }; int main() { { P p; var alias=p.assign(7); alias.assign(8); if p.x!=8 { return 99; } } return drops; }", 1),
    ("this_early_return", "class P { int x; this assign(int n) { if n<0 { return; } x=n; } }; int main() { P p; return p.assign(7).assign(-1).x; }", 7),
    ("this_explicit_return", "class P { int x; this assign(int n) { x=n; return this; } }; int main() { P p; return p.assign(7).x; }", 7),
    ("this_empty", "class P { int x=7; this identity() {} }; int main() { P p; return p.identity().identity().x; }", 7),
    ("this_unqualified", "class P { int x; this assign(int n) { x=n; } this twice(int n) { assign(n); this.assign(n+1); } }; int main() { P p; return p.twice(6).x; }", 7),
    ("this_const", "class P { int x=7; this identity() const {} int readValue() const { return x; } }; int read(P p) { return p.identity().readValue(); } int main() { P p; return read(p); }", 7),
    ("this_generic", "class Box<T> { T value; Box(T n) { value=n; } this assign(T n) { value=n; } }; int main() { Box<int> box(0); var alias=box.assign(7).assign(8); return alias.value; }", 8),
    ("this_struct", "struct P { int x; this assign(int n) { x=n; } }; int main() { P p(0); var alias=p.assign(7); alias.x=8; return p.x; }", 8),
    ("this_inherited", "class B { int x; this assign(int n) { x=n; } }; class D extends B { int y; }; int main() { D d; var alias=d.assign(7); alias.assign(8); return d.x; }", 8),
    ("this_covariant", "class B { int x; virtual this assign(int n) { x=n; } }; class D extends B { override this assign(int n) { x=n*2; } this extra() { x+=1; } }; int main() { D d; d.assign(3).extra(); &B b=d; return b.assign(4).x; }", 8),
    ("this_interface", "interface I { this touch(); }; class P implements I { int x; override this touch() { x+=1; } }; int main() { P p; &I ref=p; ref.touch().touch(); return p.x; }", 2),
    ("this_temporary_chain", "class P { int x; this assign(int n) { x=n; } int readValue() const { return x; } }; int main() { return (new P()).assign(7).readValue(); }", 7),
    ("this_ignored_then_move", "class P { int x; this assign(int n) { x=n; } }; int main() { P p; p.assign(7); var next=p; return next.x; }", 7),
    ("this_alias_scope", "class P { int x; this assign(int n) { x=n; } }; int main() { P p; { var alias=p.assign(7); } var next=p; return next.x; }", 7),
    ("this_container_name", "class P { int x=7; this length() {} }; int main() { P p; var alias=p.length(); return alias.x; }", 7),
    ("this_throws_success", "struct E { int x; }; class P { int x; this assign(int n) throws(E) { if n<0 { throw E(9); } x=n; } this add(int n) { x+=n; } }; int main() { catch(E e) { return 99; }; P p; return p.assign(7).add(2).x; }", 9),
    ("this_throws_failure", "struct E { int x; }; class P { this assign(int n) throws(E) { if n<0 { throw E(7); } } }; int main() { catch(E e) { return e.x; }; P p; p.assign(-1); return 99; }", 7),
    ("this_throw_alias", "struct E { int x; }; class P { int x; this assign(int n) throws(E) { x=n; } }; int main() { catch(E e) { return 99; }; P p; var alias=p.assign(7); alias.x=8; return p.x; }", 8),
    ("this_return_other", "class P { this wrong(&P other) { return other; } }; int main() { return 0; }", "only use 'return;'"),
    ("this_return_value", "class P { this wrong() { return 7; } }; int main() { return 0; }", "only use 'return;'"),
    ("this_static", "class P { static this wrong() {} }; int main() { return 0; }", "non-static instance method"),
    ("this_global", "this wrong() {} int main() { return 0; }", "non-static instance method"),
    ("this_field", "class P { this* next; }; int main() { P p; return 0; }", 0),
    ("this_parameter", "class P { int read(this value) { return value.x; } int x=7; }; int main() { P p; P q; return p.read(q); }", 7),
    ("this_nullable", "class P { this? empty() { return null; } }; int main() { P p; return p.empty()==null ? 7 : 0; }", 7),
    ("this_temporary_alias", "class P { this identity() {} }; int main() { var alias=(new P()).identity(); return 0; }", "temporary object"),
    ("this_temporary_return", "class P { this identity() {} }; const &P bad() { return (new P()).identity(); } int main() { return 0; }", "temporary object"),
    ("this_local_escape", "class P { this identity() {} }; &P bad() { P p; return p.identity(); } int main() { return 0; }", "cannot escape"),
    ("this_borrow_move", "class P { int value; this identity() {} }; int main() { P p; var alias=p.identity(); var moved=p; return alias.value; }", "while borrowed"),
    ("this_borrow_replace", "class P { int value; this identity() {} }; int main() { P p; var alias=p.identity(); p=new P(); return alias.value; }", "while borrowed"),
    ("this_const_alias_mutation", "class P { int x; this identity() const {} }; int main() { P p; var alias=p.identity(); alias.x=7; return 0; }", "constant"),
    ("this_throws_temporary", "struct E { int x; }; class P { this identity() throws(E) {} }; int main() { catch(E e) { return 7; }; (new P()).identity(); return 0; }", "bind the temporary object"),
]

if __name__ == "__main__":
    passed = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, detail in pool.map(run_case, CASES):
            print(("PASS " if ok else "FAIL ")+name, flush=True)
            if detail:
                print(detail, flush=True)
            passed += ok
    print(f"{passed}/{len(CASES)} this-return checks passed", flush=True)
    sys.exit(0 if passed == len(CASES) else 1)

