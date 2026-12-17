"""String extension behavior, Unicode casing and mutable-borrow regression tests."""
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
COMPILER=Path(sys.argv[1]).resolve()
def literal(value):
    if isinstance(value,str):value=value.encode('utf-8')
    return '"'+''.join(f'\\x{b:02X}' for b in value)+'"'
def run(*args,cwd=None):
    return subprocess.run(list(map(str,args)),cwd=cwd,capture_output=True,text=True,encoding='utf-8',timeout=180)
source=r'''
import std.text as text;
import std.unicode;
import std.testing as testing;
string borrowed(string source){return source.substring(1,2);}
&string mutate(&string source){return source.cut(1,2);}
test "substring copies and checks byte ranges" {
    string source="abcdef";string selected=source.substring(1,3);
    testing.expectEqual(selected,"bcd");testing.expectEqual(source,"abcdef");
    selected[0]='X';testing.expectEqual(source,"abcdef");
    testing.expectEqual(source.substring(3),"def");testing.expectEqual(source.substring(6),"");
    testing.expectEqual(source.substring(6,0),"");testing.expectEqual("".substring(0,0),"");
    testing.expectEqual(borrowed(source),"bc");
    testing.expectEqual("a\0bc".substring(1,2),"\0b");
    testing.expectEqual("\xFF\x80x".substring(0,2),"\xFF\x80");
    testing.expectEqual("Ж".substring(0,1),"\xD0");
}
test "copy owns independent bytes" {
    const string original="Привет\0🚀";string other=original.copy();other[0]='X';
    testing.expectEqual(original,"Привет\0🚀");testing.expect(other!=original);
    testing.expectEqual("".copy(),"");
}
test "cut returns the same string and chains" {
    string source="abcdef";
    {&string alias=source.cut(1,3);alias[0]='X';}
    testing.expectEqual(source,"Xcd");
    source="abcdef";mutate(source);testing.expectEqual(source,"bc");
    source="abcdef";source.cut(1,3).makeUpper().makeLower();testing.expectEqual(source,"bcd");
    source.cut(3,0);testing.expectEqual(source,"");source.cut(0);testing.expectEqual(source,"");
}
test "const conversions do not change input" {
    const string source="ПрИвЕт";string upper=source.toUpper();string lower=source.toLower();
    testing.expectEqual(source,"ПрИвЕт");testing.expectEqual(upper,"ПРИВЕТ");testing.expectEqual(lower,"привет");
    upper="editable";testing.expectEqual(source,"ПрИвЕт");
}
test "Unicode full mappings and context" {
    testing.expectEqual("Straße".toUpper(),"STRASSE");
    testing.expectEqual("İ".toLower(),"i\u{0307}");
    testing.expectEqual("ﬃ".toUpper(),"FFI");
    testing.expectEqual("ΟΣ".toLower(),"ος");testing.expectEqual("ΟΣΑ".toLower(),"οσα");
    testing.expectEqual("ΟΣ\u{0301}".toLower(),"ος\u{0301}");
    testing.expectEqual("ΟΣ\u{0301}Α".toLower(),"οσ\u{0301}α");
    testing.expectEqual("Σ".toLower(),"σ");
    testing.expectEqual("\u{1C89}\u{A7CB}\u{16EA0}".toLower(),"\u{1C8A}\u{0264}\u{16EBB}");
    testing.expectEqual("\u{1C8A}\u{0264}\u{16EBB}".toUpper(),"\u{1C89}\u{A7CB}\u{16EA0}");
}
test "case predicates require a cased scalar" {
    testing.expect("ABC123!".isUpper());testing.expect("ПРИВЕТ 🚀".isUpper());
    testing.expect("привет123".isLower());testing.expect("Ⅳ".isUpper());
    testing.expect(!"".isUpper());testing.expect(!"123🚀".isUpper());testing.expect(!"123".isLower());
    testing.expect(!"AbC".isUpper());testing.expect(!"ǅ".isUpper());testing.expect(!"ǅ".isLower());
    testing.expect("HELLO123".isUpperASCII());testing.expect("hello!".isLowerASCII());
    testing.expect(!"ПРИВЕТ".isUpperASCII());testing.expect(!"abc\xFF".isLowerASCII());
    testing.expect(!"A\xFF".isUpper());testing.expect(!"a\xFF".isLower());
}
test "mutating casing can expand UTF-8" {
    string source="straße";{&string alias=source.makeUpper();alias[0]='X';}
    testing.expectEqual(source,"XTRASSE");source.makeLower();testing.expectEqual(source,"xtrasse");
    source="İ";source.makeLower();testing.expectEqual(source,"i\u{0307}");
}
'''
# A broad independent oracle uses Python's built-in Unicode version. Test known
# older scalars here; pinned newer-UCD mappings have explicit golden cases above.
rng=random.Random(1700)
samples=[''.join(rng.choice('AbßİΟΣαЖёяⅣﬃ123!\u0301🚀\0') for _ in range(rng.randrange(25))) for _ in range(120)]
samples+=['\u0345Σ','AΣ\u0345','A\u0345Σ','Σ\u0301A','AΣ\u0301\u0345']
source+='\n test "Unicode string oracle" {\n'
for text in samples:
    source+=f'testing.expectEqual({literal(text)}.toUpper(),{literal(text.upper())});\n'
    source+=f'testing.expectEqual({literal(text)}.toLower(),{literal(text.lower())});\n'
    source+=f'testing.expectEqual({literal(text)}.isUpper(),{str(text.isupper()).lower()});\n'
    source+=f'testing.expectEqual({literal(text)}.isLower(),{str(text.islower()).lower()});\n'
source+='}\n'
source=re.sub(r'\\u\{([0-9a-fA-F]+)\}',lambda m:chr(int(m[1],16)),source)
with tempfile.TemporaryDirectory(prefix='less string methods ') as directory:
    folder=Path(directory);path=folder/'main.les';path.write_text(source,encoding='utf-8')
    result=run(COMPILER,'test',path,'-I',ROOT/'library','-o',folder/'tests.exe',cwd=folder)
    print(result.stdout+result.stderr,flush=True)
    if result.returncode:sys.exit(1)
    negatives={
        'const cut':'const string s="abc";s.cut(1,1);',
        'const upper':'const string s="abc";s.makeUpper();',
        'borrowed parameter':'string f(string s){s.cut(1);return s;} int main(){return 0;}',
        'temporary reference':'&string s="abc".cut(1);',
        'mutation while borrowed':'string s="abc";const char[..] bytes=s[0..3];s.cut(1);return bytes[0];',
        'returned local reference':'&string f(){string s="abc";return s.cut(1);}int main(){return 0;}',
    }
    for name,body in negatives.items():
        text='import std.text as text;\n'+(body if 'int main' in body else 'int main(){'+body+'return 0;}')
        path.write_text(text,encoding='utf-8');result=run(COMPILER,path,'-I',ROOT/'library','--check')
        assert result.returncode!=0,(name,result.stdout,result.stderr)
        expected='while borrowed' if name=='mutation while borrowed' else 'cannot escape' if name=='returned local reference' else 'no matching overload'
        assert expected in result.stderr,(name,result.stderr)
        print('PASS rejected '+name,flush=True)
    failures={
        'start past end':'"abc".substring(4,0);',
        'count past end':'"abc".substring(2,2);',
        'count overflow':'"abc".substring(1,0xFFFFFFFFFFFFFFFF as usize);',
        'cut range':'string s="abc";s.cut(4);',
        'invalid UTF-8 conversion':literal(b'\xff')+'.toUpper();',
    }
    branches=''.join('if index=='+str(i)+' {'+body+'}' for i,body in enumerate(failures.values()))
    path.write_text('import std.text as text;import std.system as system;int main(){var args=system.arguments();int index=args[1].parseInt()??-1;'+branches+'return 0;}',encoding='utf-8')
    result=run(COMPILER,path,'-I',ROOT/'library','-o',folder/'failure.exe')
    assert result.returncode==0,(result.stdout,result.stderr)
    for i,name in enumerate(failures):
        result=run(folder/'failure.exe',str(i))
        assert result.returncode==70,(name,result.returncode,result.stdout,result.stderr)
        expected='valid UTF-8' if name=='invalid UTF-8 conversion' else 'substring range'
        assert expected in result.stderr,(name,result.stderr)
        print('PASS runtime boundary '+name,flush=True)
