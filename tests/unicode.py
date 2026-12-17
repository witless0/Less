"""Unicode library, binary pipes, and hidden Windows console integration tests."""
from pathlib import Path
import os
import random
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
COMPILER = Path(sys.argv[1]).resolve()
passed = 0

def check(name, condition, detail=""):
    global passed
    if not condition:
        raise AssertionError(name + "\n" + str(detail))
    passed += 1
    print("PASS " + name, flush=True)

def build(folder, name, source):
    path = folder / (name + ".les")
    path.write_text(source, encoding="utf-8")
    exe = folder / (name + ".exe")
    result = subprocess.run([str(COMPILER), str(path), "-I", str(ROOT / "library"), "-o", str(exe)], capture_output=True, timeout=120)
    check(name + "_build", result.returncode == 0, result.stdout + result.stderr)
    return exe

SEMANTICS = r'''
import std.unicode;
import std.console as console;

usize borrowedCount(uString value) { return value.codePointCount(); }

int main() {
    uString text("AЯ🚀");
    if text.byteCount()!=7 || text.codePointCount()!=3 || borrowedCount(text)!=3 { return 1; }
    if (text.codePointAt(0) ?? 0)!=65 || (text.codePointAt(1) ?? 0)!=0x42F ||
       (text.codePointAt(2) ?? 0)!=0x1F680 || text.codePointAt(3)!=null { return 2; }
    if text.codePointAt(0xFFFF_FFFF)!=null { return 3; }
    uString? part=text.substring(1,2);
    if part==null { return 4; }
    if (part as string)!="Я🚀" { return 5; }
    if text.substring(2,2)!=null || text.substring(4,0)!=null { return 6; }
    uString? emptyPart=text.substring(3,0);
    if emptyPart==null { return 7; }
    if !emptyPart.empty() { return 8; }
    if !text.insert(1,"世界") || (text as string)!="A世界Я🚀" { return 9; }
    if !text.erase(1,2) || (text as string)!="AЯ🚀" { return 10; }
    if !text.replace(0,0x1F30D) || (text as string)!="🌍Я🚀" { return 11; }
    if !text.replace(0,65) || (text as string)!="AЯ🚀" { return 12; }
    if text.replace(3,65) || text.replace(0,0xD800) || text.erase(0,4) || text.insert(4,"x") { return 13; }
    if !text.appendCodePoint(0x1F642) || text.appendCodePoint(0x110000) { return 14; }
    text.appendUTF8("!");
    uString suffix("終");
    text.append(suffix);
    if (text as string)!="AЯ🚀🙂!終" { return 15; }
    u32[] points=text.toCodePoints();
    if points.length()!=6 || points[5]!=0x7D42 { return 16; }
    uString combining("é");
    if combining.codePointCount()!=2 || combining.byteCount()!=3 { return 17; }
    uString zero("A\0B");
    if zero.codePointCount()!=3 || (zero.codePointAt(1) ?? 1)!=0 { return 18; }
    if !isValidUTF8("Привет 世界 🚀") || isValidUTF8("\xC0\xAF") || isValidUTF8("\xED\xA0\x80") { return 19; }
    if isValidUTF8("\xF4\x90\x80\x80") || isValidUTF8("\xE2\x82") { return 20; }
    uString repaired("a\xE2\x82b");
    if (repaired as string)!="a�b" { return 21; }
    if tryFromUTF8("\xFF")!=null { return 22; }
    uString? strict=tryFromUTF8("Привет");
    if strict==null { return 23; }
    if strict.codePointCount()!=6 { return 24; }
    uString noText;
    if !noText.empty() || !noText.insert(0,"Я") || !noText.erase(0,1) { return 25; }
    if !noText.empty() { return 26; }
    if !suffix.equals(new uString("終")) || suffix.equals(new uString("")) { return 27; }
    console.writeLine(text);
    console.writeLine(combining);
    console.writeLine(42);
    console.writeLine(true);
    return 0;
}
'''

SANITIZER = r'''
import std.unicode;
import std.console as console;
extern "runtime.console" { int __readByte(); }
int main() {
    string bytes="";
    while true {
        int value=__readByte();
        if value<0 { break; }
        bytes+=(value as char) as string;
    }
    console.write(sanitizeUTF8(bytes));
    if isValidUTF8(bytes) { return 0; }
    return 2;
}
'''

LINE_READER = r'''
import std.unicode;
import std.console as console;
int main() {
    uString first=console.readUnicode();
    console.writeLine(first);
    console.writeLine(console.read());
    if console.inputError() { return 1; }
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="less unicode ") as directory:
    folder=Path(directory)
    semantic=build(folder,"semantics",SEMANTICS)
    result=subprocess.run([str(semantic)],capture_output=True,timeout=10)
    check("unicode_semantics_27_checks",result.returncode==0,(result.returncode,result.stdout,result.stderr))
    check("unicode_console_values",result.stdout=="AЯ🚀🙂!終\né\n42\ntrue\n".encode(),result.stdout)

    sanitizer=build(folder,"sanitizer",SANITIZER)
    rng=random.Random(715)
    samples=[b"",b"\0",bytes(range(128)),"Привет 世界 🚀 é 👨‍👩‍👧".encode(),
             b"\xc0\xaf",b"\xed\xa0\x80",b"\xf4\x90\x80\x80",b"\xe2\x82",b"a\xe2\x82b",
             b"\xf0\x90",b"\xf0\x90a",b"\xf0\x80\x80\x80"]
    samples.extend(bytes([value]) for value in range(128,256))
    samples.extend(bytes(rng.randrange(256) for _ in range(rng.randrange(1,160))) for _ in range(40))
    scalars=[0,0x7F,0x80,0x7FF,0x800,0xD7FF,0xE000,0xFFFF,0x10000,0x10FFFF]
    scalars += [value for value in (rng.randrange(0x110000) for _ in range(1000)) if not 0xD800<=value<=0xDFFF]
    samples.append("".join(map(chr,scalars)).encode())
    samples.append(("Я🚀"*6000).encode())
    for index,data in enumerate(samples):
        result=subprocess.run([str(sanitizer)],input=data,capture_output=True,timeout=10)
        expected=data.decode("utf-8",errors="replace").encode("utf-8")
        try:
            data.decode("utf-8")
            status=0
        except UnicodeDecodeError:
            status=2
        check(f"utf8_oracle_{index}",result.returncode==status and result.stdout==expected,(data,result.returncode,result.stdout,expected,result.stderr))

    reader=build(folder,"reader",LINE_READER)
    lines=[("Привет\r\n🚀\n".encode(),"Привет\n🚀\n".encode()),(b"\nnext\n",b"\nnext\n"),
           (b"tail",b"tail\n\n"),(b"",b"\n\n"),(b"a\rb\nlast\r",b"a\rb\nlast\r\n"),
           (b"\xff\n\xe2\x82\n","�\n�\n".encode())]
    for index,(data,expected) in enumerate(lines):
        result=subprocess.run([str(reader)],input=data,capture_output=True,timeout=10)
        check(f"unicode_line_{index}",result.returncode==0 and result.stdout==expected,(result.returncode,result.stdout,expected,result.stderr))

    if os.name=="nt":
        exe=folder/"windows-console.exe"
        result=subprocess.run(["g++","-std=c++20","-static","-finput-charset=UTF-8","-fexec-charset=UTF-8","-I",str(COMPILER.parent/"include"),str(ROOT/"tests"/"windows_console.cpp"),"-o",str(exe)],capture_output=True,timeout=120)
        check("windows_console_build",result.returncode==0,result.stdout+result.stderr)
        startup=subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow=0
        result=subprocess.run([str(exe)],capture_output=True,startupinfo=startup,creationflags=subprocess.CREATE_NEW_CONSOLE,timeout=15)
        check("windows_console_wide_io",result.returncode==0,(result.returncode,result.stdout,result.stderr))

print(f"{passed} Unicode/console checks passed",flush=True)
