"""Generate Less declarations for scalar and pointer functions in a C header."""

import argparse
import json
from pathlib import Path
import re
import subprocess


SCALARS = {
    "void": "void", "_Bool": "bool", "signed char": "i8", "unsigned char": "u8",
    "short": "i16", "unsigned short": "u16", "int": "i32", "unsigned int": "u32",
    "long": "i32", "unsigned long": "u32", "long long": "i64", "unsigned long long": "u64",
    "float": "f32", "double": "f64", "size_t": "usize", "ptrdiff_t": "isize",
    "intptr_t": "isize", "uintptr_t": "usize",
}
for bits in (8, 16, 32, 64):
    SCALARS[f"int{bits}_t"] = f"i{bits}"
    SCALARS[f"uint{bits}_t"] = f"u{bits}"


def resolve_type(c_type, aliases, active=()):
    match = re.fullmatch(r"(const )?([_a-zA-Z][_a-zA-Z\d ]*?)\s*(\*)?", c_type.strip())
    if not match:
        raise ValueError(f"unsupported C type {c_type!r}")
    constant, base, pointer = match.groups()
    if base not in aliases:
        return base, bool(constant), bool(pointer)
    if base in active:
        raise ValueError(f"cyclic C typedef {base!r}")
    target, target_const, target_pointer = resolve_type(aliases[base], aliases, (*active, base))
    if target_pointer and pointer:
        raise ValueError(f"multiple pointer levels are unsupported in {c_type!r}")
    # Top-level const on a pointer parameter is not part of its C ABI type.
    return target, target_const or (bool(constant) and not target_pointer), target_pointer or bool(pointer)


def less_type(c_type, aliases):
    base, constant, pointer = resolve_type(c_type, aliases)
    if base == "char" and pointer:
        # The Less byte pointer represents memory, not NUL-terminated text.
        base = "unsigned char"
    if base not in SCALARS:
        raise ValueError(f"unsupported C type {c_type!r}")
    return ("const " if constant and pointer else "") + SCALARS[base] + ("*" if pointer else "")


def declarations(tree, bare_names=False):
    prototypes = {}
    items = tree.get("inner", [])
    aliases = {item["name"]: item["type"]["qualType"] for item in items
               if item.get("kind") == "TypedefDecl"}
    for item in items:
        if item.get("kind") != "FunctionDecl":
            continue
        location = item.get("loc", {})
        if "includedFrom" in location or "offset" not in location:
            continue
        name = item["name"]
        signature = item["type"]["qualType"]
        inner = item.get("inner", [])
        if item.get("storageClass") == "static" or any(child["kind"] == "CompoundStmt" for child in inner):
            continue
        try:
            if any(child["kind"] == "AsmLabelAttr" for child in inner):
                raise ValueError("assembler link names are unsupported")
            if "(" not in signature or not signature.endswith(")") or item.get("variadic"):
                raise ValueError(f"unsupported signature {signature!r}")
            result, parameters = signature.split("(", 1)
            if parameters == ")":
                raise ValueError("use (void) to declare a function with no parameters")
            arguments = [less_type(child["type"]["qualType"], aliases)
                         for child in inner if child["kind"] == "ParmVarDecl"]
            result_type = less_type(result, aliases)
            def declared_type(value):
                return ("unsafe " if value.endswith("*") else "") + value

            args = ", ".join(f"{declared_type(arg)} arg{index}" for index, arg in enumerate(arguments))
            source_name = name if bare_names else "__" + name
            alias = "" if bare_names else f" as {name}"
            prototypes[name] = f"    export {declared_type(result_type)} {source_name}({args}){alias};"
        except ValueError as error:
            raise ValueError(f"{name}: {error}") from error
    return ["extern \"C\" {", *prototypes.values(), "}", ""]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("header", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--bare-names", action="store_true", help="keep the original C names in Less source")
    parser.add_argument("-I", action="append", default=[], metavar="DIRECTORY")
    options = parser.parse_args()
    if options.header.resolve() == options.output.resolve():
        parser.error("output must not overwrite the input header")
    command = [options.clang, "--target=x86_64-w64-windows-gnu", "-x", "c", "-std=c11",
               "-fsyntax-only", "-Xclang", "-ast-dump=json"]
    for directory in options.I:
        command.extend(("-I", directory))
    command.append(str(options.header.resolve()))
    try:
        result = subprocess.run(command, capture_output=True, check=True)
        lines = declarations(json.loads(result.stdout), options.bare_names)
    except subprocess.CalledProcessError as error:
        parser.exit(1, error.stderr.decode("utf-8", errors="replace"))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    options.output.parent.mkdir(parents=True, exist_ok=True)
    options.output.write_text("\n".join(lines), encoding="utf-8")


if __name__ == "__main__":
    main()
