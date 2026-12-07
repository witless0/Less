"""Library Array<T>, ownership, iteration, references and runtime bounds."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
COMPILER = Path(sys.argv[1]).resolve()
CASES = [
    ("shift_after_type_probe", 'int main() { int a=1; int b=16; int c=2; return a < b >> c ? 7 : 9; }', 7),
    ("temporary_element", 'int main() { var ref=(new Array<int>()).push(7)[0]; return ref; }', "temporary object"),
    ("borrow_owner_alias_replace", 'class P { int x; }; int main() { Array<P> a; a.push(new P()); var slot=a.at(0); &P p=a[0]; slot=new P(); return p.x; }', "while borrowed"),
    ("basic", 'int main() { Array<int> a; a.push(10).push(20); a.removeAt(0); return a[0]; }', 20),
    ("indexed_iteration", 'int main() { Array<int> a; a.push(3).push(4); int sum=0; for (i,x) in a { sum+=i as int+x; } return sum; }', 8),
    ("iteration", 'int main() { Array<int> a; a.push(3).push(4); int sum=0; for x in a { sum+=x; } return sum; }', 7),
    ("reserve", 'int main() { Array<int> a; a.reserve(16); if a.capacity()<16 || a.size()!=0 || !a.isEmpty() { return 99; } a.push(7); return a.pop(); }', 7),
    ("insert", 'int main() { Array<int> a; a.insert(0,3).insert(1,5).insert(1,4); return a[0]+a[1]+a[2]; }', 12),
    ("resize", 'int main() { Array<int> a; a.resize(3); a[1]=7; a.resize(2); return a[0]+a[1]+a.size() as int; }', 9),
    ("clear_reuse", 'int main() { Array<int> a; a.reserve(16).push(7).clear(); if !a.isEmpty() || a.capacity()<16 { return 99; } a.push(9); return a[0]; }', 9),
    ("set_at", 'int main() { Array<int> a; a.push(1).setAt(0,7); return a.at(0); }', 7),
    ("mutable_reference", 'int main() { Array<int> a; a.push(3); { var ref=a.at(0); ref=7; } a.push(1); return a[0]; }', 7),
    ("values", 'int main() { Array<int> a; a.push(3).push(4); var view=a.values(); view[0]=5; return a[0]+view[1]; }', 9),
    ("const_borrow", 'int sum(Array<int> a) { int result=0; for x in a { result+=x; } return result+a[0]; } int main() { Array<int> a; a.push(3).push(4); return sum(a); }', 10),
    ("mutable_borrow", 'void fill(&Array<int> a) { a.push(7); } int main() { Array<int> a; fill(a); return a[0]; }', 7),
    ("constructor_inference", 'int main() { var a=Array<int>(); a.push(7); return a[0]; }', 7),
    ("strings", 'int main() { Array<string> a; string text="abc"; a.push(text).insert(0,"hello"); a[0]="four"; return (a[0].length()+a[1].length()) as int; }', 7),
    ("string_copy", 'int main() { Array<string> a; string text="abc"; a.push(text); text[0]=\'X\'; if a[0]=="abc" && text=="Xbc" { return 7; } return 99; }', 7),
    ("bools", 'int main() { Array<bool> a; a.reserve(12).push(true).insert(0,false); a[0]=true; a.removeAt(1); if !a.pop() || !a.isEmpty() { return 99; } a.resize(3); if a[2] { return 99; } return a.capacity()>=12 ? 7 : 99; }', 7),
    ("bool_views", 'int main() { Array<bool> a; a.push(false); var view=a.values(); view[0]=true; return a[0] ? 7 : 99; }', 7),
    ("structs", 'struct P { int x; }; int main() { Array<P> a; P p(3); a.push(p); p.x=9; a.insert(1,P(4)); return a[0].x+a[1].x; }', 7),
    ("owners", 'class P { int x; P(int n) { x=n; } }; int main() { Array<P> a; P p(3); a.push(p).insert(1,new P(4)); var last=a.pop(); return a[0].x+last.x; }', 7),
    ("owner_set_at", 'class P { int x; P(int n) { x=n; } }; int main() { Array<P> a; a.push(new P(1)).setAt(0,new P(7)); return a[0].x; }', 7),
    ("owner_index_assignment", 'class P { int x; P(int n) { x=n; } }; int main() { Array<P> a; a.push(new P(1)); P p(7); a[0]=p; return a[0].x; }', 7),
    ("owner_identity", 'class P { int x; P(int n) { x=n; } }; int main() { Array<P> a; a.push(new P(1)); var item=a.at(0); item.x=7; return a[0].x; }', 7),
    ("owner_iteration", 'class P { int x; P(int n) { x=n; } }; int main() { Array<P> a; a.push(new P(3)).push(new P(4)); int sum=0; for item in a { sum+=item.x; } return sum; }', 7),
    ("owner_destructors", 'int drops=0; class P { P(int n) {} ~P() { drops+=1; } }; int main() { { Array<P> a; a.reserve(16); if drops!=0 { return 99; } a.push(new P(1)).insert(0,new P(2)); a.removeAt(0); if drops!=1 { return 98; } { var p=a.pop(); if drops!=1 { return 97; } } if drops!=2 { return 96; } a.push(new P(3)).clear(); } return drops; }', 3),
    ("nested", 'int main() { Array<Array<int>> rows; Array<int> first; first.push(7); rows.push(first); return rows[0][0]; }', 7),
    ("move_container", 'int main() { Array<int> a; a.push(7); var b=a; return b[0]; }', 7),
    ("identity_alias_mutation", 'int main() { Array<int> a; var same=a.push(3); same.push(4); return a[0]+a[1]; }', 7),
    ("bounds_read", 'int main() { Array<int> a; return a[0]; }', 70),
    ("bounds_insert", 'int main() { Array<int> a; a.insert(1,7); return 0; }', 70),
    ("bounds_remove", 'int main() { Array<int> a; a.removeAt(0); return 0; }', 70),
    ("bounds_pop", 'int main() { Array<int> a; return a.pop(); }', 70),
    ("owner_moved", 'class P { int x; }; int main() { Array<P> a; P p; a.push(p); return p.x; }', "moved value"),
    ("container_moved", 'int main() { Array<int> a; var b=a; return a.size() as int; }', "moved value"),
    ("private_storage", 'int main() { Array<int> a; a.storage.push(7); return 0; }', "private"),
    ("const_mutation", 'void bad(Array<int> a) { a.push(7); } int main() { return 0; }', "no matching overload"),
    ("const_index", 'void bad(Array<int> a) { a[0]=7; } int main() { return 0; }', "constant"),
    ("const_at", 'void bad(Array<int> a) { var ref=a.at(0); ref=7; } int main() { return 0; }', "constant"),
    ("borrow_push", 'int main() { Array<int> a; a.push(7); var ref=a.at(0); a.push(9); return ref; }', "while borrowed"),
    ("borrow_reserve", 'int main() { Array<int> a; a.push(7); var view=a.values(); a.reserve(20); return view[0]; }', "while borrowed"),
    ("borrow_remove", 'int main() { Array<int> a; a.push(7); var ref=a.at(0); a.removeAt(0); return ref; }', "while borrowed"),
    ("borrow_clear_alias", 'int main() { Array<int> a; a.push(7); var view=a.values(); &Array<int> alias=a; alias.clear(); return view[0]; }', "while borrowed"),
    ("borrow_loop", 'int main() { Array<int> a; a.push(7); for item in a { a.push(item); } return 0; }', "while borrowed"),
    ("owner_partial_move", 'class P { int x; }; int main() { Array<P> a; a.push(new P()); P p=a[0]; return p.x; }', "partial moves"),
    ("borrow_owner_replace", 'class P { int x; }; int main() { Array<P> a; a.push(new P()); &P p=a[0]; a[0]=new P(); return p.x; }', "while borrowed"),
    ("temporary_view", 'int main() { var view=(new Array<int>()).values(); return 0; }', "temporary object"),
    ("temporary_iteration", 'int main() { for x in (new Array<int>()).push(7) { return x; } return 0; }', "temporary collection"),
    ("local_view_escape", 'int[..] bad() { Array<int> a; return a.values(); } int main() { return 0; }', "cannot escape"),
]

def run_case(case):
    name, source, expected = case
    with tempfile.TemporaryDirectory(prefix="less array ") as temp:
        temp = Path(temp)
        source_path = temp / "main.les"
        source_path.write_text("import std.array;\n" + source, encoding="utf-8")
        executable = temp / "test.exe"
        args = [str(COMPILER), str(source_path), "-I", str(ROOT / "library"), "-o", str(executable)]
        if isinstance(expected, str):
            args.append("--check")
        compiled = subprocess.run(args, capture_output=True, text=True, timeout=120)
        if isinstance(expected, str):
            return name, compiled.returncode != 0 and expected in compiled.stderr, compiled.stderr if compiled.returncode == 0 or expected not in compiled.stderr else ""
        if compiled.returncode:
            return name, False, compiled.stdout + compiled.stderr
        executed = subprocess.run([str(executable)], capture_output=True, timeout=15)
        ok = executed.returncode == expected and (expected != 70 or b"Less runtime error:" in executed.stderr)
        return name, ok, "" if ok else f"exit={executed.returncode}, expected={expected}; {executed.stderr!r}"

if __name__ == "__main__":
    passed = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, detail in pool.map(run_case, CASES):
            print(("PASS " if ok else "FAIL ") + name, flush=True)
            if detail:
                print(detail, flush=True)
            passed += ok
    print(f"{passed}/{len(CASES)} Array checks passed", flush=True)
    sys.exit(0 if passed == len(CASES) else 1)
