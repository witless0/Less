"""Generic extension receivers, method type parameters and overload selection."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile
from run import run_case, COMPILER

BOX = 'class Box<T> { T item; Box(T n) { item=n; } }; '
CASES = [
    ('extension_receiver', BOX+'extension<T> Box<T> { T readValue() { return this.item; } }; int main() { Box<int> b(7); return b.readValue(); }', 7),
    ('extension_method_infer', BOX+'extension<T> Box<T> { U echo<U>(U n) { return n; } }; int main() { Box<string> b("x"); return b.echo(7); }', 7),
    ('extension_method_explicit', BOX+'extension<T> Box<T> { U echo<U>(U n) { return n; } }; int main() { Box<string> b("x"); return b.echo<int>(7); }', 7),
    ('extension_method_return_only', BOX+'extension<T> Box<T> { U zero<U>() { U result; return result; } }; int main() { Box<string> b("x"); return b.zero<int>(); }', 0),
    ('extension_const_borrow', BOX+'extension<T> const Box<T> { T readValue() { return this.item; } }; int read(Box<int> b) { return b.readValue(); } int main() { Box<int> b(7); return read(b); }', 7),
    ('extension_mutable', BOX+'extension<T> Box<T> { void assign(T n) { this.item=n; } }; int main() { Box<int> b(1); b.assign(7); return b.item; }', 7),
    ('extension_specialized', BOX+'extension<T> Box<T> { int tag() { return 3; } }; extension Box<int> { int tag() { return 7; } }; int main() { Box<int> b(1); return b.tag(); }', 7),
    ('extension_specialized_other', BOX+'extension<T> Box<T> { int tag() { return 3; } }; extension Box<int> { int tag() { return 7; } }; int main() { Box<string> b("x"); return b.tag(); }', 3),
    ('extension_nested_receiver', 'class Inner<T> { T item; }; class Box<T> { T item; }; extension<T> Box<T> { int tag() { return 3; } }; extension<T> Box<Inner<T>> { int tag() { return 7; } }; int main() { Box<Inner<int>> b; return b.tag(); }', 7),
    ('extension_multi_receiver', 'class Pair<A,B> { A first; B second; }; extension<A,B> Pair<A,B> { B echo(B value) { return value; } }; int main() { Pair<string,int> p; return p.echo(7); }', 7),
    ('extension_reference_alias', BOX+'extension<T> Box<T> { &this borrow() { return this; } }; int main() { Box<int> b(1); b.borrow().item=7; return b.item; }', 7),
    ('extension_const_alias', BOX+'extension<T> const Box<T> { const &this borrow() { return this; } }; int main() { Box<int> b(7); return b.borrow().item; }', 7),
    ('extension_overloads', BOX+'extension<T> Box<T> { int pick(int n) { return 3; } int pick(string n) { return 7; } }; int main() { Box<int> b(1); return b.pick("x"); }', 7),
    ('extension_instance_priority', 'class Box<T> { int tag() { return 7; } }; extension<T> Box<T> { int tag() { return 3; } }; int main() { Box<int> b; return b.tag(); }', 7),
    ('extension_const_choice', BOX+'extension<T> Box<T> { int tag() { return 7; } }; extension<T> const Box<T> { int tag() { return 3; } }; int main() { Box<int> b(1); return b.tag(); }', 7),
    ('extension_const_choice_borrow', BOX+'extension<T> Box<T> { int tag() { return 7; } }; extension<T> const Box<T> { int tag() { return 3; } }; int read(Box<int> b) { return b.tag(); } int main() { Box<int> b(1); return read(b); }', 3),
    ('extension_default', BOX+'extension<T> const Box<T> { int echo(int n=7) { return n; } }; int main() { Box<int> b(1); return b.echo(); }', 7),
    ('extension_temporary_const', BOX+'extension<T> const Box<T> { T readValue() { return this.item; } }; int main() { return (new Box<int>(7)).readValue(); }', 7),
    ('extension_pointer', BOX+'extension<T> Box<T> { this* pointer() { unsafe { return &this; } } }; int main() { Box<int> b(7); unsafe { return (*b.pointer()).item; } }', 7),
    ('extension_safe_navigation', BOX+'extension<T> const Box<T> { T readValue() { return this.item; } }; int main() { Box<int>? b=new Box<int>(7); return b?.readValue() ?? 0; }', 7),
    ('extension_safe_lazy', BOX+'int calls=0; int nextValue() { calls+=1; return 7; } extension<T> const Box<T> { T echo(T n) { return n; } }; int main() { Box<int>? b=null; return (b?.echo(nextValue()) ?? 3)+calls; }', 3),
    ('extension_unknown_generic', BOX+'extension<T> Box<T> { U bad(U n) { return n; } }; int main() { return 0; }', "unknown type 'U'"),
    ('extension_generic_shadow', BOX+'extension<T> Box<T> { T bad<T>(T n) { return n; } }; int main() { return 0; }', 'shadows an extension'),
    ('extension_const_mutation', BOX+'extension<T> const Box<T> { void assign(T n) { this.item=n; } }; int main() { return 0; }', 'constant'),
    ('extension_mutable_on_borrow', BOX+'extension<T> Box<T> { void assign(T n) { this.item=n; } }; int read(Box<int> b) { b.assign(7); return 0; } int main() { return 0; }', 'constant'),
    ('extension_private_field', 'class Box<T> { private T item; }; extension<T> Box<T> { T readValue() { return this.item; } }; int main() { return 0; }', 'private'),
    ('extension_static', BOX+'extension<T> Box<T> { static int bad() { return 0; } }; int main() { return 0; }', 'cannot be static'),
    ('extension_explicit_too_many', BOX+'extension<T> Box<T> { U echo<U>(U n) { return n; } }; int main() { Box<int> b(1); return b.echo<int,int>(7); }', 'no matching overload'),
    ('extension_repeated_pattern', 'class Pair<A,B> {}; extension<A,B> Pair<A,B> { int tag() { return 3; } }; extension<T> Pair<T,T> { int tag() { return 7; } }; int main() { Pair<int,int> pair; return pair.tag(); }', 7),
    ('extension_incomparable_patterns', 'class Wrap<T> {}; class Pair<A,B> {}; extension<A,B> Pair<Wrap<A>,B> { int tag() { return 3; } }; extension<A,B> Pair<A,Wrap<Wrap<B>>> { int tag() { return 7; } }; int main() { Pair<Wrap<int>,Wrap<Wrap<int>>> pair; return pair.tag(); }', 'ambiguous'),
]

if __name__ == '__main__':
    passed = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, detail in pool.map(run_case, CASES):
            print(('PASS ' if ok else 'FAIL ') + name, flush=True)
            if detail: print(detail, flush=True)
            passed += ok
    with tempfile.TemporaryDirectory(prefix='less extension modules ') as directory:
        folder = Path(directory)
        (folder/'base.les').write_text('export class Box<T> { T item; Box(T n) { item=n; } };')
        for mode in ['exported', 'private', 'transitive']:
            (folder/'extras.les').write_text('import base as base; '+('' if mode=='private' else 'export ')+'extension<T> const Box<T> { T readValue() { return this.item; } };')
            (folder/'bridge.les').write_text('import extras as extras; export int anchor() { return 0; }')
            (folder/'main.les').write_text('import base as base; import '+('bridge' if mode=='transitive' else 'extras')+'; int main() { Box<int> b(7); return b.readValue(); }')
            result = subprocess.run([str(COMPILER),str(folder/'main.les'),'-o',str(folder/'main.exe')], capture_output=True, text=True, timeout=120)
            ok = (result.returncode == 0 and subprocess.run([str(folder/'main.exe')], timeout=10).returncode == 7) if mode=='exported' else result.returncode != 0 and 'unknown member' in result.stderr
            print(('PASS ' if ok else 'FAIL ')+'extension_module_'+mode, flush=True)
            if not ok: print(result.stdout+result.stderr)
            passed += ok
    total = len(CASES)+3
    print(f'{passed}/{total} extension checks passed')
    sys.exit(0 if passed == total else 1)
