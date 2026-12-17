"""Native aligned storage, object lifetime, generic ownership and unsafe boundaries."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
COMPILER=Path(sys.argv[1]).resolve()
CASES=[
 ('primitive','int main() { int* p=unsafe memory.create<int>(7); if p==null { return 99; } int value=unsafe *p; unsafe memory.dispose(p); return value; }',7),
 ('primitive_default','int main() { int* p=unsafe memory.create<int>(); int value=unsafe *p; unsafe memory.dispose(p); return value; }',0),
 ('separate_lifetime','int born=0; int dead=0; class P { int value; P(int n) { value=n; born+=1; } ~P() { dead+=1; } }; int main() { P* p=unsafe memory.allocate<P>(); if born!=0 { return 90; } unsafe memory.construct<P>(p,7); int value=unsafe (*p).value; unsafe memory.destroy(p); if dead!=1 { return 91; } unsafe memory.construct(p,9); unsafe memory.dispose(p); return value+born+dead; }',11),
 ('string','int main() { string* p=unsafe memory.create<string>("Привет 🚀"); bool ok=unsafe (*p)=="Привет 🚀"; unsafe memory.dispose(p); return ok?7:1; }',7),
 ('string_range','int main() { string* p=unsafe memory.allocate<string>(2); unsafe memory.construct<string>(p,"one"); unsafe memory.construct<string>(p+1,"two"); bool ok=unsafe (*p)=="one" && (*(p+1))=="two"; unsafe memory.destroy(p,2); unsafe memory.deallocate(p); return ok?7:1; }',7),
 ('class_constructor','int dead=0; class P { int value; P(int n) { value=n; } ~P() { dead+=1; } }; int main() { P* p=unsafe memory.create<P>(7); int result=unsafe (*p).value; unsafe memory.dispose(p); return result+dead; }',8),
 ('generic_object','int dead=0; class P { int value=7; ~P() { dead+=1; } }; T* make<T>() { unsafe return memory.create<T>(); } int main() { P* p=make<P>(); int result=unsafe (*p).value; unsafe memory.dispose(p); return result+dead; }',8),
 ('generic_pointer','class P { int value=7; }; T* same<T>(T* p) { return p; } int main() { P* p=unsafe memory.create<P>(); P* q=same(p); int result=unsafe (*q).value; unsafe memory.dispose(p); return result; }',7),
 ('node_string','struct Node<T> { T value; this* next; }; int main() { Node<string>* p=unsafe memory.create<Node<string>>("hello"); bool ok=unsafe (*p).value=="hello" && (*p).next==null; unsafe memory.dispose(p); return ok?7:1; }',7),
 ('node_owned_class','int born=0; int dead=0; class P { int value; P(int n) { value=n; born+=1; } ~P() { dead+=1; } }; struct Node<T> { T value; this* next; }; int main() { P value(7); Node<P>* p=unsafe memory.create<Node<P>>(value); int result=unsafe (*p).value.value; unsafe memory.dispose(p); return result+born+dead; }',9),
 ('generic_node_owner','int dead=0; class P { int value; P(int n) { value=n; } ~P() { dead+=1; } }; struct Node<T> { T value; this* next; }; Node<T>* makeNode<T>(T value) { unsafe return memory.create<Node<T>>(value); } int main() { P value(7); Node<P>* p=makeNode(value); int result=unsafe (*p).value.value; unsafe memory.dispose(p); return result+dead; }',8),
 ('copyable_generic','struct Pair<T> { T first; T second; Pair(T value) { first=value; second=value; } }; int main() { Pair<string>* p=unsafe memory.create<Pair<string>>("hello"); bool ok=unsafe (*p).first=="hello" && (*p).second=="hello"; unsafe memory.dispose(p); return ok?7:1; }',7),
 ('nested_generic_node','class Container<T> { private struct Node<U> { U value; this* next; Node(U n) { value=n; } }; int read(T value) { Node<T>* p=unsafe memory.create<Node<T>>(value); int result=unsafe (*p).value as int; unsafe memory.dispose(p); return result; } }; int main() { Container<int> c; return c.read(7); }',7),
 ('constructor_borrow','class P { int value=7; }; class Box { int value; Box(P p) { value=p.value; } }; int main() { P value; Box* p=unsafe memory.create<Box>(value); int result=unsafe (*p).value; unsafe memory.dispose(p); return result+value.value; }',14),
 ('constructor_default','class P { int value; P(int n=7) { value=n; } }; int main() { P* p=unsafe memory.create<P>(); int result=unsafe (*p).value; unsafe memory.dispose(p); return result; }',7),
 ('constructor_new_class','class P { int value=7; }; class Box { P value; Box(new P p) { value=p; } }; int main() { P original; Box* p=unsafe memory.create<Box>(original); int result=unsafe (*p).value.value; unsafe memory.dispose(p); return result+original.value; }',14),
 ('alignment','alignas(64) struct P { int value=7; }; int main() { P* p=unsafe memory.create<P>(); usize address=unsafe p as usize; bool ok=address%64==0 && memory.alignmentOf<P>()==64 && memory.sizeOf<P>()>=64; unsafe memory.dispose(p); return ok?7:1; }',7),
 ('raw_aligned','int main() { void* raw=unsafe memory.allocateBytes(17,128); usize address=unsafe raw as usize; bool ok=raw!=null && address%128==0; unsafe memory.deallocateBytes(raw); return ok?7:1; }',7),
 ('raw_construct','int main() { void* raw=unsafe memory.allocateBytes(memory.sizeOf<int>(),memory.alignmentOf<int>()); int* p=unsafe memory.construct<int>(raw,7); int value=unsafe *p; unsafe memory.destroy(p); unsafe memory.deallocateBytes(raw); return value; }',7),
 ('zero','int main() { int* p=unsafe memory.allocate<int>(0); void* bytes=unsafe memory.allocateBytes(0,8); return p==null && bytes==null ? 7 : 1; }',7),
 ('overflow','int main() { usize count=0; count-=1; int* p=unsafe memory.allocate<int>(count); void* raw=unsafe memory.allocateBytes(count,16); return p==null && raw==null ? 7 : 1; }',7),
 ('null_cleanup','int main() { unsafe memory.dispose<int>(null); unsafe memory.destroy<int>(null); unsafe memory.deallocate<int>(null); unsafe memory.deallocateBytes(null); return 7; }',7),
 ('reverse_destruction','int order=0; class P { int value; P(int n) { value=n; } ~P() { order=order*10+value; } }; int main() { P* p=unsafe memory.allocate<P>(2); unsafe memory.construct<P>(p,1); unsafe memory.construct<P>(p+1,2); unsafe memory.destroy(p,2); unsafe memory.deallocate(p); return order; }',21),
 ('argument_order','int order=0; int next(int n) { order=order*10+n; return n; } struct P { int a; int b; }; int main() { P* p=unsafe memory.create<P>(next(1),next(2)); unsafe memory.dispose(p); return order; }',12),
 ('throw_argument','int born=0; struct E { int value; }; class P { P(int n) { born+=1; } }; int fail() throws(E) { throw E(7); } int main() { catch(E error) { return error.value+born; }; P* p=unsafe memory.create<P>(fail()); unsafe memory.dispose(p); return 99; }',7),
 ('unsafe_required','int main() { int* p=memory.create<int>(7); return 0; }','requires unsafe'),
 ('unsafe_destroy','int main() { int* p=null; memory.destroy(p); return 0; }','requires unsafe'),
 ('unsafe_scope','int main() { int* p=unsafe memory.create<int>(7); memory.dispose(p); return 0; }','requires unsafe'),
 ('bad_alignment','int main() { void* p=unsafe memory.allocateBytes(8,3); return 0; }',70),
 ('construct_null','int main() { int* p=null; unsafe memory.construct<int>(p,7); return 0; }',70),
 ('construct_null_literal','int main() { unsafe memory.construct<int>(null,7); return 0; }','storage pointer'),
 ('raw_default_alignment','int main() { void* raw=unsafe memory.allocateBytes(17); bool ok=raw!=null; unsafe memory.deallocateBytes(raw); return ok?7:1; }',7),
 ('misaligned','int main() { void* raw=unsafe memory.allocateBytes(32,16); byte* p=unsafe raw as byte*; unsafe memory.construct<int>((p+1) as void*,7); return 0; }',70),
 ('wrong_pointer','int main() { int* p=null; unsafe memory.destroy<string>(p); return 0; }','cannot convert'),
 ('wrong_constructor','class P { P(int n) {} }; int main() { P* p=unsafe memory.create<P>("bad"); return 0; }','no matching overload'),
 ('private_constructor','class P { private P(int n) {} }; int main() { P* p=unsafe memory.create<P>(7); return 0; }','private'),
 ('private_destructor','class P { private ~P() {} }; int main() { P* p=unsafe memory.create<P>(); unsafe memory.dispose(p); return 0; }','private'),
 ('static_class','static class P { }; int main() { P* p=unsafe memory.allocate<P>(); return 0; }','static class'),
 ('void_type','int main() { unsafe memory.allocate<void>(); return 0; }','object type'),
 ('reference_type','int main() { unsafe memory.allocate<&int>(); return 0; }','object type'),
 ('pointer_type','int main() { unsafe memory.allocate<int*>(); return 0; }','object type'),
 ('missing_type','int main() { unsafe memory.create(); return 0; }','explicit <T>'),
 ('wrong_argument_count','int main() { unsafe memory.allocate<int>(1,2); return 0; }','number of arguments'),
]
def run(item):
    name,source,expected=item
    with tempfile.TemporaryDirectory(prefix='less memory ') as directory:
        path=Path(directory)/'main.les'; path.write_text('import std.memory as memory;\n'+source,encoding='utf8')
        output=Path(directory)/'main.exe'
        args=[str(COMPILER),str(path),'-I',str(ROOT/'library'),'-o',str(output)]
        if isinstance(expected,str):args.append('--check')
        result=subprocess.run(args,capture_output=True,text=True,timeout=120)
        if isinstance(expected,str):return name,result.returncode!=0 and expected in result.stderr,result.stdout+result.stderr
        if result.returncode:return name,False,f'compiler exit={result.returncode}\n'+result.stdout+result.stderr
        result=subprocess.run([str(output)],capture_output=True,timeout=10)
        ok=result.returncode==expected and (expected!=70 or b'Less runtime error:' in result.stderr)
        return name,ok,f'exit={result.returncode}, expected={expected}\n{result.stdout!r}\n{result.stderr!r}'
if __name__=='__main__':
    passed=0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name,ok,detail in pool.map(run,CASES):
            print(('PASS ' if ok else 'FAIL ')+name,flush=True)
            if not ok:print(detail,flush=True)
            passed+=ok
    print(f'{passed}/{len(CASES)} memory checks passed')
    sys.exit(0 if passed==len(CASES) else 1)
