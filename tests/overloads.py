"""Native behavior and frontend diagnostics for overloads and conditional expressions."""
from concurrent.futures import ThreadPoolExecutor
import sys
from run import run_case

CASES = [
    ("ternary_invalidates_refinement", 'struct P { int x; }; int main() { P? p=P(7); if p!=null { true ? p=null : p=null; return p.x; } return 0; }', "nullable value requires"),
    ("overload_static_filter", 'class P { static int pick(long n) { return 7; } int pick(int n) { return 9; } }; int main() { return P.pick(1); }', 7),
    ("overload_module_shadow", 'import math as math; int answer() { return 7; } int main() { return math.answer()+answer(); }', 49),
    ("generic_borrowed_owner", 'class P { int x=7; }; int read<T>(const &T value) { return value.x; } int main() { P p; return read(p); }', 7),
    ("generic_borrowed_object", 'class P { int x=7; }; int read<T>(const &T value) { return value.x; } int forward(P value) { return read(value); } int main() { P p; return forward(p); }', 7),
    ("overload_safe_navigation", 'class P { int pick(int n) const { return 7; } int pick(string n) const { return 9; } }; int main() { P? p=new P(); return p?.pick(1) ?? 0; }', 7),
    ("overload_safe_lazy", 'int calls=0; int next() { calls+=1; return 7; } class P { int pick(int n) { return n; } }; int main() { P? p=null; int n=p?.pick(next()) ?? 3; return n+calls; }', 3),
    ("generic_owned_parameter", 'class P { int x=7; }; int read<T>(T value) { return value.x; } int main() { P p; return read(p); }', 7),
    ("ternary_assignment_branches", 'int main() { int n=0; false ? n=1 : n=7; return n; }', 7),
    ("ternary_throw_reference", 'struct E { int x; }; class P { int x=7; this identity() const throws(E) {} }; int main() { catch(E e) { return 99; }; P p; var alias=true ? p.identity() : p.identity(); return alias.x; }', 7),
    ("ternary_local_escape", 'class P { this identity() {} }; &P bad(bool flag) { P p; return flag ? p.identity() : p.identity(); } int main() { return 0; }', "cannot escape"),
    ("overload_basic", 'int pick(int x) { return 7; } int pick(string x) { return 9; } int main() { return pick(2)+pick("x"); }', 16),
    ("overload_order", 'int pick(string x) { return 9; } int pick(int x) { return 7; } int main() { return pick(2); }', 7),
    ("overload_return_inference", 'string pick(string x) { return x; } int pick(int x) { return x; } int main() { var text=pick("abc"); return text.length() as int; }', 3),
    ("overload_promotion", 'int pick(int x) { return 7; } int pick(double x) { return 9; } int main() { byte n=3; return pick(n); }', 7),
    ("overload_default", 'int pick(int x,int y=3) { return x+y; } int pick(string x) { return 9; } int main() { return pick(4); }', 7),
    ("overload_arity", 'int pick(int x) { return x; } int pick(int x,int y) { return x+y; } int main() { return pick(3)+pick(2,4); }', 9),
    ("overload_generic", 'int pick<T>(const &T x) { return 9; } int pick(string x) { return 7; } int main() { return pick("x")+pick(3); }', 16),
    ("overload_generic_return", 'T identity<T>(T x) { return x; } int main() { var x=identity(7); return x; }', 7),
    ("generic_contextual_result", 'T? absent<T>() { return null; } int? result() { return absent(); } int main() { int? value=absent(); return (value ?? 3)+(result() ?? 4); }', 7),
    ("generic_nullable_input", 'T? select<T>(T? first, T? second) { return second; } int main() { var value=select(null, 7); return value ?? 0; }', 7),
    ("generic_missing_argument", 'T? absent<T>() { return null; } int main() { var value=absent(); return 0; }', "Supply explicit type arguments"),
    ("overload_nested_pattern", 'struct Box<T> {}; int pick<T,U>(Box<T> left, Box<U> right){return 3;} int pick<T>(Box<int> left, Box<T> right){return 7;} int main(){Box<int> a;Box<bool> b;return pick(a,b);}',7),
    ("overload_nested_incomparable", 'struct Box<T> {}; int pick<T>(Box<T> left, Box<int> right){return 3;} int pick<T>(Box<int> left, Box<T> right){return 7;} int main(){Box<int> a;return pick(a,a);}',"ambiguous call"),
    ("overload_explicit_generic", 'T identity<T>(T x) { return x; } int main() { return identity<int>(7.9); }', 7),
    ("generic_create_view", 'T createView<T>(T original) { return original; } int main() { return createView(3)+createView<int>(4.9); }', 7),
    ("generic_create_view_reference", 'const T& createView<T>(const T& original) { return original; } struct Point { int x; }; int main() { Point p(4); int n=3; const int& inferred=createView(n); const Point& explicitView=createView<Point>(p); return inferred+explicitView.x; }', 7),
    ("overload_generic_array", 'int pick<T>(const &T x) { return 3; } int pick<T>(const &T[] x) { return 7; } int main() { int[] xs={1}; return pick(xs); }', 7),
    ("overload_mutable_reference", 'int pick(&int x) { x=7; return x; } int pick(const &int x) { return 9; } int main() { int n=1; return pick(n); }', 7),
    ("overload_const_reference", 'int pick(&int x) { return 7; } int pick(const &int x) { return 9; } int main() { const int n=1; return pick(n); }', 9),
    ("overload_method", 'class P { int pick(int x) { return 7; } int pick(string x) { return 9; } int run() { return pick(3); } }; int main() { P p; return p.run()+p.pick("x"); }', 16),
    ("overload_const_method", 'class P { int pick() { return 7; } int pick() const { return 9; } }; int read(P p) { return p.pick(); } int main() { P p; return p.pick()+read(p); }', 16),
    ("overload_static", 'static class P { static int pick(int n) { return 7; } static int pick(string n) { return 9; } }; int main() { return P.pick(3); }', 7),
    ("overload_generic_class", 'class Box<T> { T value; Box(T n) { value=n; } T pick(int n) const { return value; } string pick(string n) const { return n; } }; int main() { Box<int> b(7); return b.pick(0); }', 7),
    ("overload_this", 'class P { int x; this add(int n) { x+=n; } this add(string n) { x+=10; } }; int main() { P p; return p.add(2).add("a").x; }', 12),
    ("overload_virtual", 'class B { virtual int pick(int n) { return 1; } int pick(string n) { return 2; } }; class P extends B { override int pick(int n) { return 7; } }; int main() { P p; &B b=p; return b.pick(3); }', 7),
    ("overload_throws", 'struct E { int x; }; int pick(string n) throws(E) { throw E(7); } int pick(int n) { return 9; } int main() { catch(E e) { return e.x; }; if pick(1)!=9 { return 99; } return pick("x"); }', 7),
    ("overload_module", 'import math as m; int answer(string s) { return 7; } int main() { return m.answer()+answer("x"); }', 49),
    ("overload_conflict", 'int pick(int n) { return n; } string pick(i32 n) { return "x"; } int main() { return 0; }', "conflicting overload"),
    ("overload_duplicate", 'int pick(int n) { return n; } int pick(int m) { return m; } int main() { return 0; }', "conflicting overload"),
    ("overload_default_ambiguous", 'int pick(int n) { return n; } int pick(int n,int m=1) { return n; } int main() { return pick(7); }', "ambiguous call"),
    ("overload_numeric_ambiguous", 'int pick(long n) { return 1; } int pick(double n) { return 2; } int main() { return pick(7); }', "ambiguous call"),
    ("overload_cross_ambiguous", 'int pick(int a,double b) { return 1; } int pick(double a,int b) { return 2; } int main() { return pick(1,2); }', "ambiguous call"),
    ("overload_value_ref_ambiguous", 'int pick(int n) { return n; } int pick(const &int n) { return n; } int main() { int n=7; return pick(n); }', "ambiguous call"),
    ("overload_no_match", 'int pick(int n) { return n; } int main() { return pick("x"); }', "no matching overload"),
    ("overload_no_arity", 'int pick(int n) { return n; } int main() { return pick(); }', "no matching overload"),
    ("overload_invalid_default", 'int pick(int n=1,int m) { return n; } int main() { return 0; }', "also needs a default"),
    ("ternary_basic", 'int main() { return true ? 7 : 9; }', 7),
    ("ternary_nested", 'int main() { return false ? 1 : true ? 7 : 9; }', 7),
    ("ternary_precedence", 'int main() { int n=0; n=1<2 && 3>2 ? 7 : 9; return n; }', 7),
    ("ternary_lazy", 'int calls=0; int next() { calls+=1; return 7; } int main() { int x=true ? next() : next(); return x+calls; }', 8),
    ("ternary_types", 'int pick(double n) { return 7; } int pick(int n) { return 9; } int main() { return pick(false ? 1 : 2.0); }', 7),
    ("ternary_string", 'int main() { var text=false ? "a" : "abc"; return text.length() as int; }', 3),
    ("ternary_nullable", 'int main() { var n=true ? 7 : null; return n ?? 9; }', 7),
    ("ternary_refinement", 'struct P { int x; }; int main() { P? p=P(7); return p!=null ? p.x : 0; }', 7),
    ("ternary_throw_skipped", 'struct E { int x; }; int fail() throws(E) { throw E(9); } int main() { catch(E e) { return e.x; }; return true ? 7 : fail(); }', 7),
    ("ternary_throw_selected", 'struct E { int x; }; int fail() throws(E) { throw E(7); } int main() { catch(E e) { return e.x; }; return false ? 9 : fail(); }', 7),
    ("ternary_throw_condition", 'struct E { int x; }; bool condition() throws(E) { return true; } int main() { catch(E e) { return 99; }; return condition() ? 7 : 9; }', 7),
    ("ternary_owners", 'class P { int x; P(int n) { x=n; } }; int main() { P a(7); P b(9); var selected=true ? a : b; return selected.x; }', 7),
    ("ternary_moved", 'class P { int x; }; int main() { P a; P b; var selected=true ? a : b; return a.x; }', "moved value"),
    ("ternary_mismatch", 'int main() { var n=true ? "x" : 7; return 0; }', "incompatible types"),
    ("ternary_missing_colon", 'int main() { return true ? 7; }', "expected ':'"),
]

CASES += [
    ("reference_result_assignment", 'class Box<T> { T item; T& get() { return item; } }; int main() { Box<int> b; b.get() = 7; return b.get(); }', 7),
    ("const_reference_result_assignment", 'struct Box { int item; const int& get() const { return item; } }; int main() { Box b; b.get() = 7; return 0; }', "cannot assign to constant"),
    ("value_result_assignment", 'int get() { return 0; } int main() { get() = 7; return 0; }', "assignment requires an lvalue"),
    ("callable_operator", 'struct Box { int operator()(int n=7) const { return n; } int operator()(string n) const { return 9; } }; int main() { Box b; if b("x") != 9 { return 1; } return b(); }', 7),
    ("callable_reference", 'class Box { int n; int& operator()() { return n; } }; int main() { Box b; b() = 7; return b(); }', 7),
    ("multidimensional_index", 'struct Box<T> { T n; T& operator[](int x, int y) { return n; } int operator[](string key) const { return 2; } }; int main() { Box<int> b; b[0, 1] = 7; return b[1, 0] + b["x"] - 2; }', 7),
    ("index_value_assignment", 'struct Box { int operator[](int index) const { return 4; } }; int main() { Box b; b[0] = 7; return 0; }', "assignment requires an lvalue"),
    ("builtin_multi_index", 'int main() { int[3] values; return values[0, 1]; }', "multiple indices require"),
    ("operator_shift_and_division", 'struct Box { int operator<<(int n) const { return n + 1; } int operator>>(int n) const { return n - 1; } int operator/(int n) const { return n * 2; } int operator%(int n) const { return n + 2; } }; int main() { Box b; return (b << 2) + (b >> 2) + (b / 1) + (b % 1) - 2; }', 7),
    ("operator_comparison_unary", 'struct Box { bool operator<(int n) const { return n > 2; } bool operator!() const { return false; } int operator~() const { return 7; } }; int main() { Box b; if b < 3 && !(!b) { return ~b; } return 0; }', 7),
    ("operator_compound", 'struct Box { int n; void operator+=(int i) { n = n + i; } void operator<<=(int i) { n = n + 2 * i; } }; int main() { Box b; b += 3; b <<= 2; return b.n; }', 7),
    ("throwing_operator_reference", 'exception OutOfRange { int index; }; struct Box { int n; int& operator[](int i) throws OutOfRange { if i!=0 { throw OutOfRange(i); } return n; } }; int main() { Box b; catch(OutOfRange e) { return e.index+b.n; }; b[0]=4; return b[3]; }', 7),
    ("throwing_operator_void", 'exception E {}; struct Box { int n; void operator+=(int i) throws E { if i<0 { throw E(); } n+=i; } }; int main() { Box b; catch(E e) { return 99; }; b+=7; return b.n; }', 7),
    ("throwing_operator_call_generic", 'exception E<T> { T value; }; struct Box<T> { T value; int operator()(bool error=false) const throws E<T> { if error { throw E<T>(value); } return 3; } }; int main() { Box<int> b(4); int result=0; catch(E<int> e) { return result+e.value; }; result=b(); return b(true); }', 7),
    ("throwing_operator_as", 'exception E { int value; }; struct Box { int n; int operator as() throws E { if n<0 { throw E(-n); } return n; } string operator as() throws E { return n as string; } }; int main() { catch(E e) { return e.value; }; Box a(42); if (a as string)!="42" { return 99; } Box b(-7); return b as int; }', 7),
    ("throwing_operator_unhandled", 'exception E {}; struct Box { int operator<<(int i) const throws E { throw E(); } }; int main() { Box b; return b << 1; }', "operator << requires a matching catch"),
    ("operator_comparison_private", 'struct Box { private bool operator<(int x) const { return true; } }; int main() { Box b; return (b < 3) as int; }', "private"),
    ("operator_reserved", 'struct Box { bool operator&&(bool other) { return other; } };', "invalid overload"),
    ("operator_duplicate", 'struct Box { int operator<<(int n) { return n; } int operator<<(int m) { return m; } };', "conflicting overload"),
]

if __name__ == "__main__":
    passed = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, detail in pool.map(run_case, CASES):
            print(("PASS " if ok else "FAIL ") + name, flush=True)
            if detail:
                print(detail, flush=True)
            passed += ok
    print(f"{passed}/{len(CASES)} overload and conditional checks passed", flush=True)
    sys.exit(0 if passed == len(CASES) else 1)
