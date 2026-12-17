"""Scoped unsafe expressions and single statements, including permission boundaries."""
from concurrent.futures import ThreadPoolExecutor
import sys
from run import run_case

READ = 'int read(int* p) { unsafe { return *p; } } '
WRITE = 'void write(int* p) { unsafe { *p=7; } } '
CASES = [
    ('unsafe_call', WRITE+'int main() { int value=1; unsafe write(&value); return value; }', 7),
    ('unsafe_initializer_call', READ+'int main() { int value=7; int result=unsafe read(&value); return result; }', 7),
    ('unsafe_write', 'int main() { int value=1; int* p=unsafe &value; unsafe *p=7; return value; }', 7),
    ('unsafe_read', 'int main() { int value=7; int* p=unsafe &value; return unsafe *p; }', 7),
    ('unsafe_initializer_deref', 'int main() { int value=7; int* p=unsafe &value; int result=unsafe *p; return result; }', 7),
    ('unsafe_var_deref', 'int main() { int value=7; int* p=unsafe &value; var result=unsafe *p; return result; }', 7),
    ('unsafe_var_arithmetic', 'int main() { int[2] values={3,4}; int* p=unsafe &values[0]; var result=unsafe *p+*(p+1); return result; }', 7),
    ('unsafe_var_statement', 'int main() { int value=7; int* p=unsafe &value; unsafe var result=*p; return result; }', 7),
    ('unsafe_var_class_alias', 'class P { int value=1; }; int main() { P p; P* pointer=unsafe &p; var alias=unsafe *pointer; alias.value=7; return p.value; }', 7),
    ('unsafe_declaration', 'int main() { int value=7; unsafe int* p=&value; return unsafe *p; }', 7),
    ('unsafe_cast', 'int main() { int value=7; int* p=unsafe &value; usize address=unsafe p as usize; int* q=unsafe address as int*; return unsafe *q; }', 7),
    ('unsafe_arithmetic', 'int main() { int[2] values={3,7}; int* p=unsafe &values[0]; int* q=unsafe p+1; return unsafe *q; }', 7),
    ('unsafe_full_expression', 'int main() { int[2] values={3,4}; int* p=unsafe &values[0]; int total=unsafe *p+*(p+1); return total; }', 7),
    ('unsafe_parentheses', 'int main() { int value=7; int* p=unsafe &value; return (unsafe *p)+0; }', 7),
    ('unsafe_argument', READ+'int twice(int value) { return value*2; } int main() { int value=7; return twice(unsafe read(&value)); }', 14),
    ('unsafe_if_statement', 'int main() { int value=7; int* p=unsafe &value; unsafe if *p==7 { return *p; } return 0; }', 7),
    ('unsafe_loop_statement', 'int main() { int value=0; int* p=unsafe &value; unsafe while *p<7 { *p+=1; } return value; }', 7),
    ('unsafe_nested', 'int main() { int value=7; int* p=unsafe &value; unsafe { unsafe return unsafe *p; } }', 7),
    ('unsafe_pointer_return', 'class P { int value=7; this* pointer() { unsafe return &this; } }; int main() { P p; return unsafe (*p.pointer()).value; }', 7),
    ('unsafe_method_generic', 'class P<T> { T read(T* p) { unsafe return *p; } }; int main() { P<int> p; int value=7; return unsafe p.read(&value); }', 7),
    ('unsafe_return_flow', 'struct P { int value; }; int main() { P? p=null; if p==null { unsafe return 7; } return p.value; }', 7),
    ('unsafe_throw_call', 'struct E { int value; }; int read(int* p) throws(E) { unsafe return *p; } int main() { catch(E e) { return 99; }; int value=7; int result=unsafe read(&value); return result; }', 7),
    ('unsafe_call_scope', WRITE+'int main() { int value=0; unsafe write(&value); int* p=&value; return 0; }', 'cannot convert'),
    ('unsafe_statement_scope', 'int main() { int value=0; int* p=unsafe &value; unsafe *p=7; return *p; }', 'unsafe'),
    ('unsafe_argument_scope', 'int sum(int* p,int value) { unsafe return *p+value; } int main() { int value=7; int* p=unsafe &value; return sum(unsafe &value,*p); }', 'unsafe'),
    ('unsafe_parentheses_scope', 'int main() { int value=7; int* p=unsafe &value; return (unsafe *p)+*p; }', 'unsafe'),
    ('unsafe_borrow_tracking', 'class P { int value; this identity() {} }; int main() { P p; var alias=unsafe p.identity(); var moved=p; return alias.value; }', 'while borrowed'),
    ('unsafe_missing_expression', 'int main() { int value=unsafe ; return 0; }', 'expected'),
]

if __name__ == '__main__':
    passed = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, detail in pool.map(run_case, CASES):
            print(('PASS ' if ok else 'FAIL ')+name, flush=True)
            if detail: print(detail, flush=True)
            passed += ok
    print(f'{passed}/{len(CASES)} unsafe prefix checks passed')
    sys.exit(0 if passed==len(CASES) else 1)
