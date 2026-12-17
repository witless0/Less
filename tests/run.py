"""End-to-end compiler tests: compile real native executables and verify their behavior."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile

COMPILER = Path(sys.argv[1]).resolve()
ROOT = Path(__file__).resolve().parents[1]

CASES = [
    ("literal", "int main() { return 42; }", 42),
    ("ternary", "int main() { return 2 ^ 3 ^ 2 == 512 && -2 ^ 2 == -4 && 2 ^ -0 == 1 ? 0 : 1; }", 0),
    ("power", "int main() { if 2 ^ 3 ^ 2 == 512 && -2 ^ 2 == -4 && 2 ^ -0 == 1 { return 0; } return 1; }", 0),
    ("arithmetic", "int main() { int x = 10; x ^= 2; x ^^= 7; return (x % 20) + (0x10 >> 2); }", 23),
    ("loops", "int main() { int sum=0; for (int i=0; i<10; i+=1) { if i==3 { continue; } sum+=i; } while sum<50 { sum+=1; } for (;;) { break; } return sum; }", 50),
    ("ranges", "int main() { int sum=0; for i in 0..=5 { sum+=i; } for j in 0..2 ^ 2 { sum+=j; } return sum; }", 21),
    ("arrays", "int main() { int[4] a; a[1]=7; var s=a[1..=2]; s[1]=9; return a[2]+s[0]; }", 16),
    ("nested_arrays", "int main() { int[3][2] a; a[1][2]=17; return a[1][2]; }", 17),
    ("vectors", "int main() { int[] a; a.push(7); a.push(9); int sum=0; for (i,x) in a { sum+=i+x; } return sum; }", 17),
    ("maps", 'int main() { [string:int] scores; scores["a"]=7; if scores.contains("a") { return scores["a"]; } return 1; }', 7),
    ("tuples", "int main() { var t=(7,9); var one=(4,); var unit=(); return t.0+t.1+one.0; }", 20),
    ("nullable", "int main() { int? a=null; int? b=7; return (a ?? 3)+(b ?? 0); }", 10),
    ("strings", 'int main() { string s="game"; s[0]=\'G\'; var t=$"{s}:{42}"; return t.length() as int; }', 7),
    ("lambda", "int main() { int n=7; var f=(int x) -> x+n; n=8; return f(2); }", 10),
    ("owned_lambda", "int main() { int n=7; var f=[new n](int x) -> x+n; n=8; return f(2); }", 9),
    ("recursion", "int f(int n) { if n<2 { return n; } return f(n-1)+f(n-2); } int main() { return f(8); }", 21),
    ("forward_call", "int first() { return second(); } int second() { return 9; } int main() { return first(); }", 9),
    ("default_argument", "int add(int x,int y=3) { return x+y; } int main() { return add(4); }", 7),
    ("struct", "struct Point { int x; int y; }; int main() { Point p(3,4); Point q=p; q.x=5; return p.x+q.x; }", 8),
    ("generic", "struct Box<T> { T value; Box(T x) { value=x; } }; int main() { Box<int> b(7); return b.value; }", 7),
    ("operator", "struct P { int x; P operator+(P b) { return P(x+b.x); } }; int main() { P a(3); P b(4); var c=a+b; return c.x; }", 7),
    ("static_class", "public static class Math { public const int value=7; public static int answer() { return value; } }; int main() { return Math.answer(); }", 7),
    ("layout", "packed struct P { byte x; int y; }; alignas(16) struct Q { long x; long y; }; int main() { return sizeof(P) as int + offsetof(P,y) as int + sizeof(Q) as int; }", 22),
    ("comptime", "comptime int square(int x) { return x*x; } int main() { return comptime square(7); }", 49),
    ("ffi", 'extern "C" { int abs(int x); } int main() { return abs(-7); }', 7),
    ("ffi_source_name", 'extern "C" { int __absolute(int x) as abs; } int main() { return __absolute(-7); }', 7),
    ("switch", "int main() { int x=2; return switch x { case 1: 7; case 2: 9; default: 0; }; }", 9),
    ("module", "import { answer } from math; int main() { return answer(); }", 42),
    ("module_alias", "import math as m; int main() { return m.answer(); }", 42),
    ("module_relative", "import math; int main() { return .math.answer(); }", 42),
    ("module_relative_alias", "import math as numbers; int main() { return numbers.answer(); }", 42),
    ("module_unqualified_class", "import math; int main() { Sample value(42); return value.number; }", 42),
    ("module_qualified_type", "import math; int main() { .math.Sample value = .math.Sample(42); return value.number; }", 42),
    ("example_core", (ROOT / "examples/core.les").read_text(), 60),
    ("example_ownership", (ROOT / "examples/ownership.les").read_text(), 1),
    ("example_events", (ROOT / "examples/events.les").read_text(), 42),
    ("example_errors", (ROOT / "examples/errors.les").read_text(), 7),
    ("nullable_flow", "int main() { int? n=7; if n!=null { return n+1; } return 0; }", 8),
    ("nullable_short", "int main() { int? n=7; if n!=null && n>3 { return n; } return 0; }", 7),
    ("safe_navigation", "struct P { int x; }; int main() { P? p=P(7); P? q=null; return (p?.x ?? 0)+(q?.x ?? 3); }", 10),
    ("property", "class P { int x; P(int n) { x=n; } int value { get -> x; set(v) -> x=v; } }; int main() { P p(3); p.value=7; return p.value; }", 7),
    ("extension", "struct P { int x; }; extension P { int twice() { return this.x*2; } }; int main() { P p(7); return p.twice(); }", 14),
    ("generic_constructor", "struct Box<T> { T x; Box(T n) { x=n; } }; int main() { var b=Box<int>(7); return b.x; }", 7),
    ("inheritance", "class B { int x; B(int n) { x=n; } virtual int read() { return x; } }; class D extends B { D(int n) { super(n); } override int read() { return x+1; } }; int main() { D d(7); &B b=d; return b.read(); }", 8),
    ("power_operator", "struct P { int x; P operator^(int n) { return P(x*n); } }; int main() { P p(7); var q=p^3; return q.x; }", 21),
    ("error_propagation", "struct E { int x; }; int f() throws(E) { throw E(7); } int g() throws(E) { return f()+1; } int main() { catch(E e) { return e.x; }; return g(); }", 7),
    ("exception_payload", "exception InvalidNumber { int value; }; int check(int value) throws InvalidNumber { if value < 0 { throw InvalidNumber(value); } return value; } int forward(int value) throws InvalidNumber { return check(value); } int main() { int caught=0; try { caught=forward(-7); } catch(InvalidNumber error) { caught=-error.value; } return caught; }", 7),
    ("generic_exception_dispatch", "exception ReadError<T> { T value; }; type NumberError = ReadError<i32>; int read<T>(T value) throws ReadError<T> { throw ReadError<T>(value); } int main() { catch(ReadError<string> text) { return 99; }; catch(NumberError number) { return number.value; }; return read(7); }", 7),
    ("direct_local_error_with_other_throws", "exception E<T> { T value; }; int get() throws E<string> { catch(E<int> e) { return e.value; }; throw E<int>(7); } int main() { catch(E<string> e) { return 99; }; return get(); }", 7),
    ("scope_catch_rethrow_to_earlier_handler", "exception E<T> { T value; }; int main() { catch(E<int> outer) { return outer.value; }; catch(E<string> inner) { throw E<int>(7); }; throw E<string>(\"x\"); }", 7),
    ("try", "struct E { int x; }; int f() throws(E) { throw E(7); } int main() { int result=0; try { result=f(); result=99; } catch(E e) { result=e.x; } return result; }", 7),
    ("try_multiple_catches", 'exception E<T> { T value; }; int read(int n) throws(E<int>, E<string>) { if n==1 { throw E<int>(2); } if n==2 { throw E<string>("abc"); } return 1; } int main() { int result=0; for i in 0..=2 { try { defer result+=1; result+=read(i); } catch(E<int> error) { result+=error.value; } catch(E<string> error) { result+=error.value.length() as int; } } return result; }', 9),
    ("try_catch_rethrows_outside_chain", 'exception E<T> { T value; }; int main() { try { try { throw E<int>(1); } catch(E<int> error) { throw E<string>("abc"); } catch(E<string> error) { return 99; } } catch(E<string> error) { return error.value.length() as int; } }', 3),
    ("try_followed_by_scope_catch", 'exception First { int value; }; exception Later { int value; }; int main() { int result=0; try { throw First(3); } catch(First e) { result=e.value; } catch(Later e) { return e.value+result; }; throw Later(4); }', 7),
    ("shortcircuit_error", "struct E { int x; }; bool f() throws(E) { throw E(7); } int main() { catch(E e) { return 99; }; bool a=false && f(); bool b=true || f(); if !a && b { return 0; } return 1; }", 0),
    ("coalesce_error", "struct E { int x; }; int f() throws(E) { throw E(7); } int main() { catch(E e) { return 99; }; int? a=7; return a ?? f(); }", 7),
    ("multi_catch", "struct E { int x; }; struct F { int x; }; int f() throws(E,F) { throw F(9); } int main() { catch(E e) { return 1; }; catch(F e) { return e.x; }; return f(); }", 9),
    ("guarded_switch", "enum E { A(int x), B }; int main() { E e=E.A(7); return switch e { case E.A(x) if x>3: x; case E.A(x): 0; case E.B: 1; }; }", 7),
    ("pointer", "int main() { int x=7; unsafe { int* p=&x; *p=9; } return x; }", 9),
    ("reference", "int inc(&int x) { x+=1; return x; } int main() { int x=7; inc(&x); return x; }", 8),
    ("deep_copy", "class P { int x; P(int n) { x=n; } }; int change(new P p) { p.x=9; return p.x; } int main() { P p(7); int n=change(p); return p.x+n; }", 16),
    ("target_tuple", "struct P { int x; int y; P(int a,int b) { x=a; y=b; } }; class W { int result; W(P p) { result=p.x+p.y; } }; int main() { W w((3,4)); return w.result; }", 7),
    ("multiple_for_init", "int main() { int n=0; for(int i=0,int j=3; i<3; i+=1) { n+=i+j; } return n; }", 12),
    ("throwing_loop", "struct E { int x; }; bool check(int x) throws(E) { if x==3 { throw E(7); } return true; } int main() { catch(E e) { return e.x; }; int i=0; while check(i) { i+=1; } return 99; }", 7),
    ("throwing_for", "struct E { int x; }; int step(int x) throws(E) { if x==3 { throw E(7); } return x+1; } int main() { catch(E e) { return e.x; }; for(int i=0;i<10;i=step(i)) { if i<5 { continue; } } return 99; }", 7),
    ("example_features", (ROOT / "examples/features.les").read_text(), 32),
    ("runtime_bounds", "int main() { int[2] a; int i=3; return a[i]; }", 70),
    ("runtime_divide", "int main() { int n=0; return 7/n; }", 70),
    ("runtime_power", "int main() { int n=-1; return 2^n; }", 70),
    ("runtime_shift", "int main() { int n=32; return 1<<n; }", 70),
    ("byte_escapes", r'int main() { string a="\x41B"; string b="\01"; if a.length()==2 && a[0]==65 && a[1]==66 && b.length()==2 && b[0]==0 && b[1]==49 { return 0; } return 1; }', 0),
    ("leading_zero_decimal", "int main() { return 008+012; }", 20),
    ("shadow_ffi", 'extern "C" { int abs(int x); } int main() { int abs=7; return abs; }', 7),
    ("string_parameter_borrows", 'bool shared(string text,const &string original) { unsafe { return text.data()==original.data(); } } int main() { string text="a string long enough to require its own buffer"; if shared(text,text) { return 0; } return 1; }', 0),
    ("string_parameter_forwarding", 'bool shared(string text,const &string original) { unsafe { return text.data()==original.data(); } } bool relay(string text,const &string original) { return shared(text,original); } int main() { string text="abc"; if relay(text,text) { return 0; } return 1; }', 0),
    ("string_parameter_alias", 'bool shared(string text,const &string original) { var alias=text; unsafe { return alias.data()==original.data(); } } int main() { string text="abc"; if shared(text,text) { return 0; } return 1; }', 0),
    ("string_mutable_parameter", 'void change(&string text) { text[0]=\'X\'; text+="!"; } int main() { string text="abc"; change(text); if text[0]==\'X\' && text.length()==4 { return 0; } return 1; }', 0),
    ("string_new_parameter", 'bool change(new string text,const &string original) { bool separate=false; unsafe { separate=text.data()!=original.data(); } text[0]=\'X\'; text+="!"; return separate && original[0]==\'a\' && text[0]==\'X\'; } int main() { string text="a string long enough to require its own buffer"; if change(text,text) && text[0]==\'a\' { return 0; } return 1; }', 0),
    ("string_literal_parameter", 'int count(string text="abc") { return text.length() as int; } int main() { return count()+count("12345"); }', 8),
    ("string_method_parameter", 'class Reader { bool shared(string text,const &string original) { unsafe { return text.data()==original.data(); } } }; int main() { Reader reader; string text="abc"; if reader.shared(text,text) { return 0; } return 1; }', 0),
    ("string_constructor_parameter", 'class Reader { bool shared; Reader(string text,const &string original) { unsafe { shared=text.data()==original.data(); } } }; int main() { string text="abc"; Reader reader(text,text); if reader.shared { return 0; } return 1; }', 0),
    ("string_lambda_parameter", 'int main() { string text="abc"; var shared=(string value,const &string original) -> { unsafe { return value.data()==original.data(); } }; if shared(text,text) { return 0; } return 1; }', 0),
    ("string_lambda_new_parameter", 'int main() { string text="abc"; var change=(new string value) -> { value[0]=\'X\'; return value[0]; }; if change(text)==\'X\' && text[0]==\'a\' { return 0; } return 1; }', 0),
    ("string_parameter_slice", 'int read(string text) { var bytes=text[..]; return bytes[1]; } int main() { return read("abc"); }', 98),
    ("string_nullable_parameter", 'int read(string? text) { if text!=null { return text.length() as int; } return 0; } int main() { string? text="abc"; return read(text); }', 3),
    ("string_std_import", 'import std.borrow as borrow; int main() { string text="abc"; if borrow.shared(text,text) { return 0; } return 1; }', 0),
    ("module_qualified_path", 'import std.borrow; int main() { string text="abc"; if std.borrow.shared(text,text) { return 0; } return 1; }', 0),
    ("as_string_integer", 'int main() { if (42 as string)=="42" && (-17 as string)=="-17" && (0 as string)=="0" { return 0; } return 1; }', 0),
    ("as_string_int64", 'int main() { long n=-9223372036854775807-1; u64 u=0xFFFF_FFFF_FFFF_FFFF; if (n as string)=="-9223372036854775808" && (u as string)=="18446744073709551615" { return 0; } return 1; }', 0),
    ("as_string_float", 'int main() { double n=1.2345678901234567; if (1.5 as string)=="1.5" && (1.25f as string)=="1.25" && (n as string)=="1.2345678901234567" { return 0; } return 1; }', 0),
    ("as_string_bool", 'int main() { if (true as string)=="true" && (false as string)=="false" { return 0; } return 1; }', 0),
    ("as_string_char", 'int main() { char c=\'A\'; var zero=\'\\0\' as string; if (c as string)=="A" && zero.length()==1 && zero[0]==0 { return 0; } return 1; }', 0),
    ("as_string_bytes", 'int main() { byte a=65; i8 b=-8; if (a as string)=="65" && (b as string)=="-8" && $"{a}:{b}"=="65:-8" { return 0; } return 1; }', 0),
    ("as_string_identity", 'int main() { string s="a\\0b"; var t=s as string; t[0]=\'X\'; if s[0]==\'a\' && t.length()==3 && t[1]==0 { return 0; } return 1; }', 0),
    ("as_string_once", 'int calls=0; int next() { calls+=1; return 7; } int main() { var s=next() as string; if s=="7" && calls==1 { return 0; } return 1; }', 0),
    ("as_string_default", 'int length(string text=42 as string) { return text.length() as int; } int main() { return length(); }', 2),
    ("as_string_nullable_guard", 'int main() { int? x=42; if x!=null { if (x as string)=="42" { return 0; } } return 1; }', 0),
    ("as_operator_class", 'class Player { int number; Player(int n) { number=n; } string operator as() { return $"Player#{number}"; } }; int main() { Player p(7); string text=p as string; if text=="Player#7" && p.number==7 && $"{p}"==text { return 0; } return 1; }', 0),
    ("as_operator_multiple", 'class Number { int value; Number(int n) { value=n; } string operator as() { return value as string; } int operator as() { return value; } double operator as() { return value as double; } }; int main() { Number n(7); if (n as int)==7 && (n as double)==7.0 && (n as string)=="7" { return 0; } return 1; }', 0),
    ("as_operator_struct", 'struct Point { int x; int y; string operator as() { return $"({x}, {y})"; } }; int main() { Point p(3,4); if (p as string)=="(3, 4)" { return 0; } return 1; }', 0),
    ("as_operator_borrowed", 'class Number { int value; Number(int n) { value=n; } string operator as() { return value as string; } }; string describe(Number n) { return n as string; } int main() { Number n(42); if describe(n)=="42" && n.value==42 { return 0; } return 1; }', 0),
    ("as_operator_temporary", 'class Number { int value; Number(int n) { value=n; } string operator as() { return value as string; } }; int main() { if ((new Number(42)) as string)=="42" { return 0; } return 1; }', 0),
    ("as_operator_inherited", 'class Base { int x; Base(int n) { x=n; } string operator as() { return x as string; } }; class Derived extends Base { Derived(int n) { super(n); } }; int main() { Derived d(7); if (d as string)=="7" { return 0; } return 1; }', 0),
    ("as_operator_virtual", 'class Base { virtual string operator as() { return "base"; } }; class Derived extends Base { override string operator as() { return "derived"; } }; int main() { Derived d; &Base b=d; if (b as string)=="derived" { return 0; } return 1; }', 0),
    ("as_operator_generic", 'struct Box<T> { T value; string operator as() { return value as string; } }; int main() { Box<int> b(7); if (b as string)=="7" { return 0; } return 1; }', 0),
    ("as_string_loop", 'int main() { string result=""; for i in 1..5 { result+=i as string; } if result=="1234" { return 0; } return 1; }', 0),
    ("as_string_char_interpolation", 'int main() { char a=\'A\'; if $"{a}"=="A" { return 0; } return 1; }', 0),
    ("list_dynamic", 'int main() { int[] xs={1,2,3}; xs.push(4); return xs[0]+xs[1]+xs[2]+xs[3]; }', 10),
    ("list_fixed", 'int main() { int[3] xs={1,2,3}; return xs[0]+xs[1]+xs[2]; }', 6),
    ("list_partial_fixed", 'int main() { int[4] xs={7,8}; return xs[0]+xs[1]+xs[2]+xs[3]; }', 15),
    ("list_empty", 'int main() { int[] xs={}; int[3] ys={}; if xs.length()==0 && ys[0]==0 && ys[2]==0 { return 0; } return 1; }', 0),
    ("list_zero_array", 'int main() { int[0] xs={}; return xs.length() as int; }', 0),
    ("list_trailing_comma", 'int main() { int[] xs={1,2,3,}; return xs[2]; }', 3),
    ("list_expressions", 'int twice(int x) { return x*2; } int main() { int n=7; int[] xs={n,twice(n),n+1}; return xs[0]+xs[1]+xs[2]; }', 29),
    ("list_inferred", 'T first<T>(T[] values) { return values[0]; } int main() { var xs={7,2,3}; return first(xs); }', 7),
    ("borrow_after_last_use", 'void grow(int[]& a) { a.pushBack(2); } int main() { int[] a={7}; var view=a[..]; int value=view[0]; grow(a); return value; }', 7),
    ("field_borrow_after_last_use", 'struct Buffer { int[] values; }; int main() { Buffer b; b.values.pushBack(7); var view=b.values[..]; int value=view[0]; b.values={2}; return value; }', 7),
    ("list_strings", 'int main() { string[] xs={"a","bc"}; xs[0]="hello"; return (xs[0].length()+xs[1].length()) as int; }', 7),
    ("list_bools", 'int main() { bool[] xs={true,false,true}; if xs[0] && !xs[1] && xs[2] { return 0; } return 1; }', 0),
    ("list_bool_references", 'int main() { bool[] xs={true,false}; { var s=xs[..]; s[1]=true; } for value in xs { value=!value; } bool[] copy=xs; copy[0]=true; xs.resize(4); xs.push(true); xs.pop(); if !xs[0] && !xs[1] && !xs[2] && !xs[3] && copy[0] { return 0; } return 1; }', 0),
    ("list_nullable", 'int main() { int?[] xs={null,7}; return (xs[0] ?? 3)+(xs[1] ?? 0); }', 10),
    ("list_numeric_conversion", 'int main() { int n=7; double[] xs={n,1.5}; if xs[0]==7.0 && xs[1]==1.5 { return 0; } return 1; }', 0),
    ("list_nested_dynamic", 'int main() { int[][] xs={{1,2},{3,4,5},{}}; xs[0].push(7); return xs[0][2]+xs[1][2]+xs[2].length() as int; }', 12),
    ("list_nested_fixed", 'int main() { int[3][2] xs={{1,2,3},{4}}; return xs[0][2]+xs[1][0]+xs[1][2]; }', 7),
    ("list_mixed_nested", 'int main() { int[2][] xs={{1,2},{3,4}}; return xs[0][0]+xs[1][1]; }', 5),
    ("list_assignment", 'int main() { int[] xs={1}; xs={7,8}; int[3] ys={9}; ys={1,2}; return xs[1]+ys[0]+ys[1]+ys[2]; }', 11),
    ("list_return", 'int[] make() { return {7,8}; } int main() { var xs=make(); return xs[1]; }', 8),
    ("list_argument", 'int sum(int[] xs) { int n=0; for x in xs { n+=x; } return n; } int main() { return sum({1,2,3}); }', 6),
    ("list_const_reference_argument", 'int first(const &int[] xs) { return xs[0]; } int main() { return first({7,8}); }', 7),
    ("list_default_argument", 'int first(int[] xs={7,8}) { return xs[0]; } int main() { return first(); }', 7),
    ("list_global", 'int[] xs={7,8}; int main() { return xs[1]; }', 8),
    ("list_field", 'struct S { int[] xs={7,8}; }; int main() { S s; return s.xs[1]; }', 8),
    ("list_const", 'int main() { const int[] xs={7,8}; return xs[1]; }', 8),
    ("list_tuple_elements", 'struct P { int x; int y; }; int main() { P[] xs={(1,2),(3,4)}; return xs[1].x+xs[1].y; }', 7),
    ("list_ownership", 'int destroyed=0; class P { int x; P(int n) { x=n; } ~P() { destroyed+=1; } }; int main() { { P a(1); P[] xs={a,new P(2)}; if xs[0].x+xs[1].x!=3 { return 99; } } return destroyed; }', 2),
    ("list_fixed_ownership", 'class P { int x; P(int n) { x=n; } }; int main() { P[2] xs={new P(3),new P(4)}; return xs[0].x+xs[1].x; }', 7),
    ("list_evaluation_order", 'int counter=0; int next() { counter+=1; return counter; } int main() { int[] xs={next(),next(),next()}; return xs[0]*100+xs[1]*10+xs[2]; }', 123),
    ("list_throwing_order", 'struct E { int x; }; int counter=0; int first() { counter=counter*10+1; return 1; } int second() throws(E) { counter=counter*10+2; return 2; } int third() { counter=counter*10+3; return 3; } int main() { catch(E e) { return 99; }; int[] xs={first(),second(),third()}; if counter==123 && xs[1]==2 { return 0; } return 1; }', 0),
    ("list_throw_stops", 'struct E { int x; }; int touched=0; int fail() throws(E) { throw E(7); } int later() { touched=1; return 0; } int main() { catch(E e) { if touched==0 { return e.x; } return 99; }; int[] xs={1,fail(),later()}; return 98; }', 7),
    ("list_decimal_extent", 'int main() { int[008] xs={1,2}; return xs.length() as int; }', 8),
    ("const_method_borrow", 'class P { int x=7; int readValue() const { return x; } }; int inspect(P p) { return p.readValue(); } int main() { P p; return inspect(p); }', 7),
    ("const_struct_method", 'struct P { int x; int readValue() const { return x; } }; int main() { const P p=P(7); return p.readValue(); }', 7),
    ("coalesce_pointer_width", 'int main() { usize? value=7; usize? missing=null; return ((value ?? 0)+(missing ?? 3)) as int; }', 10),
    ("coalesce_refined", 'int main() { usize? value=7; if value==null { return 99; } return (value ?? 0) as int; }', 7),
    ("pointer_array_arithmetic", 'int main() { int[3] xs={10,20,30}; unsafe { int* p=&xs[0]; *(p+1)=99; } return xs[1]; }', 99),
]

NEGATIVE = [
    ("missing_semicolon", "int main() { return 1 }", "expected ';'"),
    ("const_mut", "int main() { const mut int x=1; return x; }", "cannot be combined"),
    ("const_assignment", "int main() { const int x=1; x=2; return x; }", "constant"),
    ("move", "class P { int x; }; int main() { P a; var b=a; return a.x; }", "moved value"),
    ("conditional_move", "class P { int x; }; int main() { P a; if true { var b=a; } return a.x; }", "moved value"),
    ("partial_move", "class P { int x; }; struct S { P p; }; int main() { S s; var p=s.p; return 0; }", "partial moves"),
    ("borrow_move", "class P { int x; }; int main() { P a; &P r=a; var b=a; return r.x; }", "while borrowed"),
    ("escape", "int[..] bad() { int[4] a; return a[..]; } int main() { return 0; }", "cannot escape"),
    ("slice_end", "int main() { int[4] a; var s=a[..=]; return 0; }", "explicit end"),
    ("static_member", "static class M { int x; }; int main() { return 0; }", "static or const"),
    ("static_instance", "static class M { static int f() { return 0; } }; int main() { M m; return 0; }", "cannot instantiate"),
    ("catch_fallthrough", "struct E { int x; }; int main() { catch(E e) { int x=1; }; return 0; }", "must terminate"),
    ("missing_catch", "struct E { int x; }; int f() throws(E) { throw E(1); } int main() { return f(); }", "requires a matching catch"),
    ("generic_exception_wrong_catch", "exception E<T> { T value; }; int f() throws E<int> { throw E<int>(7); } int main() { try { return f(); } catch(E<string> error) { return 99; } }", "for 'E<int>'"),
    ("try_duplicate_catch_alias", 'exception E<T> { T value; }; type Same = E<i32>; int main() { try { throw E<int>(7); } catch(E<int> first) { return 0; } catch(Same duplicate) { return 1; } }', "duplicate catch"),
    ("try_last_catch_needs_return", 'exception E<T> { T value; }; int main() { try { throw E<int>(7); } catch(E<int> first) { return 0; } catch(E<string> second) {} }', "control reaches end"),
    ("generic_exception_wrong_throws", "exception E<T> { T value; }; int f() throws E<string> { throw E<int>(7); } int main() { return 0; }", "for 'E<int>'"),
    ("exhaustiveness", "enum E { A, B }; int main() { E e=E.A; return switch e { case E.A: 1; }; }", "non-exhaustive"),
    ("null", "int main() { int n=null; return n; }", ""),
    ("undefined", "int main() { return missing; }", ""),
    ("private_import", "import { secret } from math; int main() { return secret(); }", "does not export"),
    ("private_relative", "import math; int main() { return .math.secret(); }", "does not export"),
    ("module_removed_implicit_alias", "import math; int main() { return math.answer(); }", "unknown identifier"),
    ("module_import_spelling_unchanged", "import .math; int main() { return 0; }", "expected identifier"),
    ("module_removed_short_name", 'import std.borrow; int main() { return borrow.shared("a","a") ? 1 : 0; }', "unknown identifier"),
    ("private_explicit_alias", "import math as m; int main() { return m.secret(); }", ""),
    ("std_missing_module", "import std.missing; int main() { return 0; }", "module not found: std.missing"),
    ("invalid_char", "int main() { char c='ab'; return 0; }", "exactly one byte"),
    ("invalid_escape", r'int main() { string s="\q"; return 0; }', "unknown escape"),
    ("break", "int main() { break; return 0; }", "outside loop"),
    ("resize_borrow", "int main() { int[] a; a.push(1); var s=a[..]; a.push(2); return s[0]; }", "while borrowed"),
    ("borrow_across_alias", "int main() { int[] a={1}; var view=a[..]; var alias=view; a.pushBack(2); return alias[0]; }", "while borrowed"),
    ("borrow_across_defer", "int main() { int[] a={1}; var view=a[..]; int n=0; defer { n=view[0]; } a.pushBack(2); return n; }", "while borrowed"),
    ("borrow_across_mutating_call", "void grow(int[]& a) { a.pushBack(2); } int main() { int[] a={1}; var view=a[..]; grow(a); return view[0]; }", "while borrowed"),
    ("borrow_field_replacement", "struct Buffer { int[] values; }; int main() { Buffer b; b.values.pushBack(1); var view=b.values[..]; b.values={2}; return view[0]; }", "while borrowed"),
    ("borrow_field_escape", "struct View { int[..] contents; }; int main() { View v; int[] a={1}; v.contents=a[..]; return v.contents[0]; }", "untracked storage"),
    ("nullable_access", "struct P { int x; }; int main() { P? p=null; return p.x; }", "requires a null check"),
    ("wrong_catch", "struct E { int x; }; struct F { int x; }; int f() throws(F) { throw F(1); } int main() { catch(E e) { return 1; }; return f(); }", "requires a matching catch"),
    ("for_move", "class P { int x; }; int main() { P p; for(int i=0;i<3;i+=1) { var q=p; } return 0; }", "outer owner"),
    ("missing_return", "int main() { int x=1; }", ""),
    ("string_borrow_mutation", 'void change(string text) { text[0]=\'X\'; } int main() { return 0; }', "constant"),
    ("string_borrow_assignment", 'void change(string text) { text="other"; } int main() { return 0; }', "constant"),
    ("string_borrow_append", 'void change(string text) { text+="!"; } int main() { return 0; }', "constant"),
    ("string_borrow_to_mutable", 'void change(&string text) { text[0]=\'X\'; } void forward(string text) { change(text); } int main() { return 0; }', "cannot bind a mutable reference"),
    ("string_lambda_borrow_mutation", 'int main() { var change=(string text) -> { text[0]=\'X\'; }; return 0; }', "constant"),
    ("string_borrow_slice_mutation", 'void change(string text) { var bytes=text[..]; bytes[0]=65; } int main() { return 0; }', "constant"),
    ("string_borrow_alias_mutation", 'void change(string text) { var alias=text; alias[0]=65; } int main() { return 0; }', "constant"),
    ("as_operator_parameters", 'class P { string operator as(int n) { return "x"; } }; int main() { return 0; }', "takes no parameters"),
    ("as_operator_static", 'class P { static string operator as() { return "x"; } }; int main() { return 0; }', "instance operator"),
    ("as_operator_global", 'string operator as() { return "x"; } int main() { return 0; }', "inside a class or struct"),
    ("as_operator_void", 'class P { void operator as() {} }; int main() { return 0; }', "concrete value return type"),
    ("as_operator_reference", 'class P { &string operator as() { string x="x"; return x; } }; int main() { return 0; }', "concrete value return type"),
    ("as_operator_duplicate", 'class P { string operator as() { return "a"; } string operator as() { return "b"; } }; int main() { return 0; }', "duplicate operator as"),
    ("as_operator_duplicate_alias", 'class P { int operator as() { return 1; } i32 operator as() { return 2; } }; int main() { return 0; }', "duplicate operator as"),
    ("as_operator_implicit", 'class P { string operator as() { return "x"; } }; int main() { P p; string s=p; return 0; }', ""),
    ("as_operator_readonly", 'class P { int x; string operator as() { x=3; return "x"; } }; int main() { return 0; }', ""),
    ("as_operator_missing", 'class P { int x; }; int main() { P p; string s=p as string; return 0; }', "no conversion to string"),
    ("as_string_nullable", 'int main() { int? x=null; var text=x as string; return 0; }', "non-null value"),
    ("as_operator_private", 'class P { private string operator as() { return "x"; } }; int main() { P p; var s=p as string; return 0; }', "no conversion to string"),
    ("list_too_many", 'int main() { int[2] xs={1,2,3}; return 0; }', "too many initializer elements"),
    ("list_nested_too_many", 'int main() { int[2][2] xs={{1,2,3},{4,5}}; return 0; }', "too many initializer elements"),
    ("list_wrong_type", 'int main() { int[] xs={"bad"}; return 0; }', ""),
    ("list_scalar", 'int main() { int x={1}; return x; }', "initializer list requires an array type"),
    ("list_inferred_empty", 'int main() { var xs={}; return 0; }', "explicit array type"),
    ("list_slice", 'int main() { int[..] xs={1,2}; return 0; }', "non-owning slice"),
    ("list_mutable_reference", 'int main() { &int[] xs={1,2}; return 0; }', "mutable reference to a temporary"),
    ("list_missing_brace", 'int main() { int[] xs={1,2; return 0; }', "expected '}'"),
    ("list_use_after_move", 'class P { int x; }; int main() { P a; P[] xs={a}; return a.x; }', "moved value"),
    ("list_duplicate_move", 'class P { int x; }; int main() { P a; P[] xs={a,a}; return 0; }', "moved value"),
    ("list_const_assignment", 'int main() { const int[] xs={1,2}; xs={3,4}; return 0; }', "constant"),
    ("const_method_mutation", 'class P { int x; void mutate() const { x=7; } }; int main() { return 0; }', ""),
    ("const_method_static", 'class P { static int readValue() const { return 7; } }; int main() { return 0; }', "non-static"),
    ("const_method_global", 'int readValue() const { return 7; } int main() { return 0; }', "non-static"),
]

def run_case(item):
    name, source, expected = item
    with tempfile.TemporaryDirectory(prefix="less test ") as folder:
        folder = Path(folder)
        path = folder / "main.les"
        path.write_text(source, encoding="utf-8")
        (folder / "math.les").write_text("export int answer() { return 42; } int secret() { return 1; } "
                                        "export struct Sample { int number; };", encoding="utf-8")
        (folder / "std").mkdir()
        (folder / "std" / "borrow.les").write_text('export bool shared(string text,const &string original) { unsafe { return text.data()==original.data(); } }', encoding="utf-8")
        output = folder / "program.exe"
        args = [str(COMPILER), str(path), "-o", str(output)]
        if isinstance(expected, str) or expected is None:
            args.append("--check")
        result = subprocess.run(args, capture_output=True, text=True, timeout=120)
        if isinstance(expected, str) or expected is None:
            if result.returncode == 0 or (isinstance(expected, str) and expected not in result.stderr):
                return name, False, "expected rejection: " + str(expected) + "\n" + result.stdout + result.stderr
            return name, True, ""
        if result.returncode:
            return name, False, result.stdout + result.stderr
        executed = subprocess.run([str(output)], capture_output=True, timeout=15)
        if executed.returncode != expected:
            return name, False, f"exit={executed.returncode}, expected={expected}\n{executed.stderr!r}"
        if expected==70 and b"Less runtime error:" not in executed.stderr:
            return name,False,"missing runtime diagnostic"
        return name, True, ""

def main():
    cases = CASES + NEGATIVE
    passed = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, detail in pool.map(run_case, cases):
            print(("PASS " if ok else "FAIL ") + name, flush=True)
            if detail:
                print(detail, flush=True)
            passed += ok
    print(f"{passed}/{len(cases)} passed", flush=True)
    return 0 if passed == len(cases) else 1

if __name__ == "__main__":
    sys.exit(main())
