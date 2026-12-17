"""Transparent exported aliases, constructor calls and module visibility."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile
from run import run_case

ROOT=Path(__file__).resolve().parents[1]
COMPILER=Path(sys.argv[1]).resolve()
VEC='struct Vector2<T> { T x; T y; }; '
CASES=[
 ('alias_vector',VEC+'export type Vec2f=Vector2<float>; int main() { Vec2f v(3.0f,4.0f); return (v.x+v.y) as int; }',7),
 ('generic_alias_ctor',VEC+'export type Vec<T>=Vector2<T>; int main() { var v=Vec<int>(3,4); return v.x+v.y; }',7),
 ('generic_alias_chain','type Items<T>=T[]; type Wrap<U>=Items<Items<U>>; int main() { Wrap<int> values={{3,4}}; return values[0][0]+values[0][1]; }',7),
 ('generic_alias_scope','type T=int; type Items<T>=T[]; Items<float> make(){return {7.0f};} int main(){return make()[0] as int;}',7),
 ('generic_alias_bad_arity','type Items<T>=T[]; int main(){Items value; return 0;}','wrong number of generic arguments'),
 ('generic_alias_cycle','type A<T>=B<T>; type B<T>=A<T>; int main(){return 0;}','cyclic type alias'),
 ('alias_constructor',VEC+'type Vec2f=Vector2<float>; int main() { var v=Vec2f(3.0f,4.0f); return (v.x+v.y) as int; }',7),
 ('alias_signature',VEC+'type Vec2f=Vector2<float>; Vec2f makeVec() { return Vec2f(3.0f,4.0f); } float sum(Vec2f v) { return v.x+v.y; } int main() { return sum(makeVec()) as int; }',7),
 ('alias_class','class Box<T> { T value; Box(T v) { value=v; } }; type IntBox=Box<int>; int main() { IntBox box(7); return box.value; }',7),
 ('alias_primitive','export type Index=usize; int main() { Index value=7; return value as int; }',7),
 ('alias_pointer','type Pointer=int*; int main() { int value=7; Pointer p=unsafe &value; return unsafe *p; }',7),
 ('alias_array','type Numbers=int[]; int main() { Numbers values={3,4}; return values[0]+values[1]; }',7),
 ('alias_suffix','type Number=int; int main() { Number[2] values={3,4}; const &Number first=values[0]; return first+values[1]; }',7),
 ('alias_chain',VEC+'type First=Second; type Second=Vector2<float>; int main() { First v(3.0f,4.0f); return (v.x+v.y) as int; }',7),
 ('alias_nullable','type Maybe=int?; int main() { Maybe value=7; return value ?? 0; }',7),
 ('alias_static','class P { static int value() { return 7; } }; type Alias=P; int main() { return Alias.value(); }',7),
 ('alias_same_type',VEC+'type Vec2f=Vector2<float>; int main() { Vec2f a(3.0f,4.0f); Vector2<float> b=a; return (b.x+b.y) as int; }',7),
 ('alias_generic_constructor_expression','struct Vector2<T> { T x; T y; Vector2(T a,T b) { x=a; y=b; } Vector2<T> operator+(const Vector2<T> other) { return Vector2<T>(this.x+other.x,this.y+other.y); } }; type Vec2f=Vector2<float>; int main() { Vec2f a(1.0f,2.0f); Vec2f b(2.0f,2.0f); var c=a+b; return (c.x+c.y) as int; }',7),
 ('alias_local_shadow','type Number=int; int main() { int Number=7; return Number; }',7),
 ('alias_unknown','type Alias=Missing; int main() { return 0; }',"unknown type 'Missing'"),
 ('alias_cycle','type A=B; type B=A; int main() { return 0; }','cyclic type alias'),
 ('alias_self_cycle','type A=A; int main() { return 0; }','cyclic type alias'),
 ('alias_duplicate','type Number=int; type Number=float; int main() { return 0; }','already declared'),
 ('alias_record_conflict','class P {}; type P=int; int main() { return 0; }','already declared'),
 ('alias_arity','class Box<T> {}; type Bad=Box<int,string>; int main() { return 0; }','number of generic arguments'),
 ('alias_overload_duplicate','type Number=int; int pick(int n) { return n; } int pick(Number n) { return n; } int main() { return 0; }','conflicting overload'),
 ('alias_pointer_depth','type Pointer=int*; int main() { Pointer* p; return 0; }','aliased pointer'),
]
if __name__=='__main__':
    passed=0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name,ok,detail in pool.map(run_case,CASES):
            print(('PASS ' if ok else 'FAIL ')+name,flush=True)
            if detail:print(detail,flush=True)
            passed+=ok
    with tempfile.TemporaryDirectory(prefix='less alias modules ') as directory:
        folder=Path(directory)
        (folder/'base.les').write_text('export struct Vector2<T> { T x; T y; };')
        (folder/'aliases.les').write_text('import base as base; export type Vec2f=Vector2<float>; export type Vec<T>=Vector2<T>; type Hidden=int;')
        for name,source,expected in [
            ('selected','import { Vec2f } from aliases; int main() { Vec2f v(3.0f,4.0f); return (v.x+v.y) as int; }',7),
            ('selected_generic','import { Vec } from aliases; int main() { Vec<int> v(3,4); return v.x+v.y; }',7),
            ('private','import aliases as aliases; int main() { Hidden value; return 0; }',"unknown type 'Hidden'"),
            ('actual_vector','import std.vector; export type Vec2f=Vector2<float>; int main() { Vec2f v(7.0f); return v.x==7.0f && v.y==7.0f ? 7 : 1; }',7),
        ]:
            path=folder/'main.les';path.write_text(source)
            exe=folder/'main.exe'
            args=[str(COMPILER),str(path),'-I',str(ROOT/'library'),'-o',str(exe)]
            if isinstance(expected,str):args.append('--check')
            result=subprocess.run(args,capture_output=True,text=True,timeout=120)
            ok=(result.returncode!=0 and expected in result.stderr) if isinstance(expected,str) else result.returncode==0 and subprocess.run([str(exe)],timeout=10).returncode==expected
            print(('PASS ' if ok else 'FAIL ')+'alias_module_'+name,flush=True)
            if not ok:print(result.stdout+result.stderr)
            passed+=ok
    total=len(CASES)+4
    print(f'{passed}/{total} type alias checks passed')
    sys.exit(0 if passed==total else 1)
