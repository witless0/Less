# 01. Your first Less program

[Previous](00-setup.md) · [Course index](../tutorial.md) · [Next](02-expressions-and-control-flow.md)

Save this as `first.les`.

<!-- course-example: {"file": "first.les", "stdout": "Hello, Less!"} -->
```less
import std.console;

int main() {
    std.console.writeLine("Hello, Less!");
    return 0;
}
```

```powershell
.\build\lessc.exe first.les -I library --check
.\build\lessc.exe run first.les -I library -o build\first.exe
```

Expected output from the program:

```text
Hello, Less!
```

`import std.console;` loads the console module. Use the full qualifier `std.console.writeLine` or call an unambiguous imported export by name, such as `writeLine`. To write `console.writeLine`, declare `import std.console as console;`. For a sibling file, `import input;` lets you write `.input.InputController` or just `InputController` if that export is unambiguous.

A variable can use the same name as the final component of a module path. After `import std.window;`, `Window window(800, 450, "Preview");` gives you `window.poll()` alongside the module constant `std.window.KEY_ESCAPE`.

`int main()` is the entry point and returns an integer exit status to the operating system. Use `0` for success. Braces delimit a block, semicolons terminate statements such as imports and calls, and `#` starts a line comment. The `run` command builds and executes the program. You can run the generated `build\first.exe` again without recompiling.

**Try it.** Print two lines, then remove the semicolon from the second call and run `--check`. Read the file, line, column, and message together. A missing delimiter can be reported at the next token.

---

[Previous](00-setup.md) · [Course index](../tutorial.md) · [Next](02-expressions-and-control-flow.md)
