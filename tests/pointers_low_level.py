"""Native raw-pointer examples and rejection of unsupported safe operations."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import sys
from run import run_case

CASES = [
    ('pointer_malloc_free', (Path(__file__).resolve().parents[1]/'examples/pointers_low_level.les').read_text(), 0),
    ('pointer_null', 'int main() { int* p=null; if p!=null { return 1; } return 0; }', 0),
    ('pointer_null_argument', 'int check(int* p) { return p==null ? 7 : 1; } int main() { return check(null); }', 7),
    ('pointer_null_class', 'class Node { this* next=null; }; int main() { Node node; return node.next==null ? 7 : 1; }', 7),
    ('pointer_null_return', 'int* empty() { return null; } int main() { return empty()==null ? 7 : 1; }', 7),
    ('pointer_bytes', 'int main() { u32 value=0x11223344; unsafe { byte* bytes=(&value) as byte*; if *bytes!=0x44 { return 1; } *bytes=0xAA; } return value==0x112233AA ? 0 : 2; }', 0),
    ('pointer_integer_address', 'int main() { int value=7; unsafe { usize address=(&value) as usize; int* p=address as int*; return *p; } }', 7),
    ('pointer_class_address', 'class Node { int value=7; }; int main() { Node node; unsafe { Node* p=&node; return (*p).value; } }', 7),
    ('pointer_size', 'int main() { return sizeof(int*)==8 && sizeof(usize)==8 && sizeof(int)==4 ? 0 : 1; }', 0),
    ('pointer_unsafe_deref', 'int main() { int* p=null; return *p; }', 'unsafe'),
    ('pointer_unsafe_cast', 'int main() { int* p=0 as int*; return 0; }', 'unsafe'),
    ('pointer_unsafe_arithmetic', 'int main() { int* p=null; var next=p+1; return 0; }', 'unsafe'),
]
if __name__ == '__main__':
    passed = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, detail in pool.map(run_case, CASES):
            print(('PASS ' if ok else 'FAIL ')+name, flush=True)
            if detail: print(detail, flush=True)
            passed += ok
    print(f'{passed}/{len(CASES)} low-level pointer checks passed')
    sys.exit(0 if passed==len(CASES) else 1)
