"""Native text tests with byte/Unicode oracles and strict numeric boundaries."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
COMPILER = Path(sys.argv[1]).resolve()

def literal(value):
    if isinstance(value, str):
        value = value.encode("utf-8")
    return '"' + ''.join(f"\\x{byte:02X}" for byte in value) + '"'

def program(name, statements):
    body = []
    checks = 0
    for statement in statements:
        if isinstance(statement, tuple):
            checks += 1
            condition, label = statement
            body.append(f'if !({condition}) {{ std.console.writeLine("{name}:{checks}:{label}"); return 1; }}')
        else:
            body.append(statement)
    return name, '\n'.join(body) + '\nreturn 0;', checks

groups = []
search = [
    ('find("", "") == 0', "empty"),
    ('find("abc", "", 3) == 3', "empty_at_end"),
    ('find("abc", "", 4) == null', "start_past_end"),
    ('find("abc", "a", (-1) as usize) == null', "huge_start"),
    ('"abc".contains("b") && "abc".startsWith("a") && "abc".endsWith("bc")', "extension_methods"),
    'const string immutable="abc";',
    ('immutable.find("b") == 1 && immutable.contains("")', "const_extensions"),
]
rng = random.Random(2407)
alphabet = [0, 1, 32, 65, 66, 67, 128, 192, 255]
for i in range(80):
    source = bytes(rng.choice(alphabet) for _ in range(rng.randrange(20)))
    needle = bytes(rng.choice(alphabet) for _ in range(rng.randrange(6)))
    if i % 3 == 0 and source:
        start = rng.randrange(len(source))
        needle = source[start:start + rng.randrange(1, 5)]
    start = rng.randrange(len(source) + 3)
    s, n = literal(source), literal(needle)
    result = source.find(needle, start)
    expected = "null" if result < 0 else str(result)
    search += [
        (f'find({s}, {n}, {start}) == {expected}', f"find_{i}"),
        (f'contains({s}, {n}) == {str(needle in source).lower()}', f"contains_{i}"),
        (f'startsWith({s}, {n}) == {str(source.startswith(needle)).lower()}', f"prefix_{i}"),
        (f'endsWith({s}, {n}) == {str(source.endswith(needle)).lower()}', f"suffix_{i}"),
    ]
groups.append(program("byte_search", search))

processing = [
    ('trim(" \\t\\r\\n") == ""', "trim_empty"),
    ('"  abc  ".trim() == "abc"', "trim_method"),
    ('"aaaaa".replace("aa", "X") == "XXa"', "replace_nonoverlap"),
    ('replace("a", "a", "aa") == "aa"', "replacement_not_rescanned"),
    ('replace("abc", "", "X") == "abc"', "empty_needle_noop"),
    ('replace("abc", "abc", "") == ""', "delete_all"),
    (f'trim({literal(chr(0xA0) + " x " + chr(0xA0))}) == {literal(chr(0xA0) + " x " + chr(0xA0))}', "byte_trim_ascii_only"),
    'string original="a,b"; var owned=original.split(","); original="changed";',
    ('owned.size()==2 && owned[0]=="a" && owned[1]=="b"', "split_owns_strings"),
]
split_cases = [(b"", b","), (b",a,,b,", b","), (b"aaaaa", b"aa"), (b"abc", b""), (b"", b""),
               (b"a\0b\0", b"\0"), (b"\xffa\xff", b"\xff")]
for i in range(20):
    split_cases.append((bytes(rng.choice(alphabet) for _ in range(rng.randrange(16))), bytes(rng.choice(alphabet) for _ in range(rng.randrange(1, 4)))))
for i, (source, delimiter) in enumerate(split_cases):
    for keep in (True, False):
        pieces = source.split(delimiter) if delimiter else [source]
        if not keep:
            pieces = [piece for piece in pieces if piece]
        var = f"pieces{i}_{int(keep)}"
        processing.append(f'Array<string> {var}=split({literal(source)}, {literal(delimiter)}, {str(keep).lower()});')
        processing.append((f'{var}.size()=={len(pieces)}', f"split_size_{var}"))
        for j, piece in enumerate(pieces):
            processing.append((f'{var}[{j}]=={literal(piece)}', f"split_value_{var}_{j}"))
    replacement = bytes([255, 0, 65])
    expected = source.replace(delimiter, replacement) if delimiter else source
    processing.append((f'replace({literal(source)}, {literal(delimiter)}, {literal(replacement)})=={literal(expected)}', f"replace_{i}"))
groups.append(program("byte_processing", processing))

integer = []
valid_ints = {"0": 0, "+0": 0, "-0": 0, "42": 42, " -42\t": -42, "2147483647": 2147483647,
              "-2147483648": -2147483648, "+2147483647": 2147483647, "000000007": 7, "0" * 128 + "7": 7}
for value, expected in valid_ints.items():
    integer.append((f'parseInt({literal(value)})=={expected}', "valid_int"))
for value in ["", " \t\r\n\v\f", "+", "-", "+-1", "--1", "1 2", "1.0", "1e2", "0x10", "1_000", "12x",
              "2147483648", "-2147483649", "9" * 128, "1\0", "１２", "١٢", b"\xff42"]:
    integer.append((f'parseInt({literal(value)})==null', "invalid_int"))
integer += [('" 7 ".parseInt()==7', "int_method"), ('" TRUE ".parseBool()==true', "bool_method")]
for value in ["true", "TRUE", "TrUe", " \ttrue\r\n"]:
    integer.append((f'parseBool({literal(value)})==true', "true_bool"))
for value in ["false", "FALSE", "FaLsE", " false "]:
    integer.append((f'parseBool({literal(value)})==false', "false_bool"))
for value in ["", "1", "0", "yes", "true!", "false\0", "t rue", "truе", b"\xfffalse"]:
    integer.append((f'parseBool({literal(value)})==null', "invalid_bool"))
groups.append(program("integer_bool", integer))

floating = []
for fn in ["parseFloat", "parseDouble"]:
    for value, expected in [("0", "0.0"), ("+1.25", "1.25"), ("-.5", "-0.5"), ("1.", "1.0"), (".125", "0.125"), (" 1.25e+2 ", "125.0"), ("001.25", "1.25"), ("0e9999", "0.0")]:
        floating.append((f'{fn}({literal(value)})=={expected}', f"{fn}_valid"))
    for value in ["", " ", "+", "-", ".", "+-1", "--1", "1e", "1e+", "1e-", "1 2", "1,25", "0x1p2", "1_000", "nan", "NaN", "nan(payload)", "inf", "-infinity", "1\0", "1e9999", "1e-9999", "１２", b"1\xff"]:
        floating.append((f'{fn}({literal(value)})==null', f"{fn}_invalid"))
    floating.append((f'(({fn}("-0") ?? 1.0) as string)=="-0"', f"{fn}_negative_zero"))
floating += [
    ('parseFloat("16777217")==16777216', "float_rounding"),
    ('parseFloat("3.4028234663852886e38")!=null', "float_max"),
    ('parseFloat("3.4028236e38")==null', "float_overflow"),
    ('parseFloat("1.401298464324817e-45")!=null', "float_subnormal"),
    ('parseFloat("1e-46")==null', "float_underflow"),
    ('parseDouble("1.7976931348623157e308")!=null', "double_max"),
    ('parseDouble("1.7976931348623159e308")==null', "double_overflow"),
    ('parseDouble("4.9406564584124654e-324")!=null', "double_subnormal"),
    ('parseDouble("1e-324")==null', "double_underflow"),
    ('"1.25".parseFloat()==1.25 && "1.25".parseDouble()==1.25', "float_methods"),
]
groups.append(program("floating", floating))

unicode = [
    f'uString source({literal("a🚀б🚀")});',
    ('source.find("🚀")==1 && source.find("🚀",2)==3', "codepoint_indices"),
    ('source.find("",4)==4 && source.find("",5)==null', "codepoint_end"),
    ('source.find("🚀",4)==null && source.find("x",(-1) as usize)==null', "unicode_bounds"),
    ('source.startsWith("a🚀") && source.endsWith("б🚀") && source.contains("🚀б")', "unicode_queries"),
    'uString rocket("🚀"); uString replacement("X");',
    ('source.find(rocket)==1 && source.contains(rocket) && source.endsWith(rocket)', "unicode_object_patterns"),
    'var replaced=source.replace(rocket,replacement);',
    ('replaced.toUTF8()=="aXбX" && source.toUTF8()=="a🚀б🚀"', "unicode_replace_owned"),
    'var parts=source.split(rocket);',
    ('parts.size()==3 && parts[0].toUTF8()=="a" && parts[1].toUTF8()=="б" && parts[2].empty()', "unicode_split"),
    'var filtered=source.split("🚀",false);',
    ('filtered.size()==2', "unicode_split_filtered"),
    'var singleton=source.split("");',
    ('singleton.size()==1 && singleton[0].equals(source)', "unicode_empty_delimiter"),
    'uString empty; var emptyParts=empty.split(","); var noParts=empty.split(",",false);',
    ('empty.find("")==0 && emptyParts.size()==1 && noParts.size()==0', "unicode_empty"),
    ('source.replace("", "X").equals(source)', "unicode_empty_replace"),
    ('source.replace(0,0x41) && source.startsWith("A")', "legacy_replace_overload"),
    'uString number(" -42 "); uString fraction("1.25"); uString flag("False");',
    ('number.parseInt()==-42 && fraction.parseFloat()==1.25 && fraction.parseDouble()==1.25 && flag.parseBool()==false', "unicode_parsers"),
    f'uString unicodeNumber({literal(chr(0xA0)+"42"+chr(0x3000))});',
    ('unicodeNumber.parseInt()==null && unicodeNumber.trim().parseInt()==42', "explicit_unicode_trim_for_numbers"),
]
whitespace = list(range(9, 14)) + [0x20, 0x85, 0xA0, 0x1680] + list(range(0x2000, 0x200B)) + [0x2028, 0x2029, 0x202F, 0x205F, 0x3000]
for i, value in enumerate(whitespace):
    unicode.append((f'isWhitespace({value})', f"whitespace_property_{i}"))
    unicode.append(f'uString ws{i}({literal(chr(value)+"x"+chr(value))});')
    unicode.append((f'ws{i}.trim().toUTF8()=="x"', f"whitespace_trim_{i}"))
unicode += [
    f'uString allSpace({literal("".join(map(chr, whitespace)))});',
    ('allSpace.trim().empty()', "all_whitespace"),
    f'uString zeroWidth({literal(chr(0x200B)+"x"+chr(0xFEFF))});',
    ('zeroWidth.trim().equals(zeroWidth) && !isWhitespace(0x200B) && !isWhitespace(0xFEFF)', "not_whitespace"),
    'uString nul("\\0x\\0");',
    ('nul.trim().equals(nul)', "nul_not_whitespace"),
]
groups.append(program("unicode", unicode))

malformed = []
bad = [b"\xffa\xff", b"\xe1\x80x", b"\xed\xa0\x80", b"\xf0\x9f", b"\x80\x80", b"\0\xff\0"]
for i, value in enumerate(bad):
    repaired = value.decode("utf-8", errors="replace")
    malformed += [
        f'uString bad{i}({literal(value)});',
        (f'bad{i}.toUTF8()=={literal(repaired)}', f"repair_{i}"),
        (f'bad{i}.find({literal(bytes([255]))})=={repaired.find(chr(0xFFFD))}', f"repaired_pattern_{i}"),
        f'var repaired{i}=bad{i}.replace({literal(bytes([255]))},"X");',
        (f'repaired{i}.toUTF8()=={literal(repaired.replace(chr(0xFFFD), "X"))} && isValidUTF8(repaired{i}.toUTF8())', f"repaired_replace_{i}"),
        f'var splitBad{i}=bad{i}.split({literal(bytes([255]))});',
        (f'splitBad{i}.size()=={len(repaired.split(chr(0xFFFD)))}', f"repaired_split_{i}"),
    ]
groups.append(program("malformed_utf8", malformed))

groups.append(program("console_input", [
    ('std.console.read().parseInt()==-42', "console_int"),
    ('std.console.read().parseDouble()==125.0', "console_double"),
    ('std.console.read().parseBool()==true', "console_bool"),
    ('std.console.read().parseInt()==null', "console_invalid_utf8"),
    ('std.console.read().parseDouble()==null && std.console.eof()', "console_eof"),
]))

def run_group(group):
    name, body, checks = group
    with tempfile.TemporaryDirectory(prefix="less text ") as folder:
        folder = Path(folder)
        source = folder / "main.les"
        source.write_text('import std.text;\nimport std.array;\nimport std.unicode;\nimport std.console;\nint main() {\n' + body + '\n}\n', encoding="utf-8")
        output = folder / "program.exe"
        built = subprocess.run([str(COMPILER), str(source), "-I", str(ROOT / "library"), "-o", str(output)], capture_output=True, text=True, timeout=180)
        if built.returncode:
            return name, False, 0, built.stdout + built.stderr
        incoming = b" -42\r\n+1.25e2\nTrUe\n\xff42\n" if name == "console_input" else b""
        ran = subprocess.run([str(output)], input=incoming, capture_output=True, timeout=20)
        return name, ran.returncode == 0, checks if ran.returncode == 0 else 0, (ran.stdout + ran.stderr).decode("utf-8", errors="replace")

if __name__ == "__main__":
    passed = checks = 0
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, ok, count, detail in pool.map(run_group, groups):
            print(("PASS " if ok else "FAIL ") + name, flush=True)
            if detail:
                print(detail, flush=True)
            passed += ok
            checks += count
    print(f"{passed}/{len(groups)} text groups; {checks} checks passed", flush=True)
    sys.exit(0 if passed == len(groups) else 1)
