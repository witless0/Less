# Learn Less

A chapter-by-chapter course for writing, testing, and debugging native Less programs. Start with the first chapter if you have never compiled a program. If you already know a C-family language, start with [ownership and borrowing](learn/06-ownership-and-borrowing.md) to see how Less passes and stores objects.

Each chapter explains the syntax in context, shows an example, and gives you something to change or check. Save examples with the indicated filenames. Keep the project files from the final chapter together.

## Foundations

| Chapter | You will learn |
| --- | --- |
| [00. Set up Less on Windows](learn/00-setup.md) | Install or build the compiler, configure GCC, and open a Less file in VS Code |
| [01. Your first Less program](learn/01-first-program.md) | Compile, run, and read the first diagnostic |
| [02. Values, expressions, and control flow](learn/02-expressions-and-control-flow.md) | Variables, numeric types, operators, conditions, and loops |
| [03. Input, strings, and nullable values](learn/03-text-and-nullability.md) | Console input, parsing, Unicode, search, and mutable string methods |
| [04. Arrays, slices, and collections](learn/04-arrays-and-collections.md) | Fixed and dynamic arrays, initializer lists, deduced lengths, bounds, and iteration |
| [05. Structs, enums, generics, and functions](learn/05-types-and-generics.md) | Named data, tagged variants, aliases, overloads, type inference, tuples, and lambdas |

## Building larger programs

| Chapter | You will learn |
| --- | --- |
| [06. Ownership, borrows, and lifetimes](learn/06-ownership-and-borrowing.md) | Value storage, default struct and class borrowing, copies, moves, and polymorphic ownership |
| [07. Typed errors and scope cleanup](learn/07-errors-and-cleanup.md) | `exception`, `throws`, `try`, `catch`, and `defer` |
| [08. Testing and compiler diagnostics](learn/08-testing-and-diagnostics.md) | Built-in tests, compiler messages, VS Code analysis, and Quick Fix |
| [09. Class design, composition, and extensions](learn/09-classes-and-extension-methods.md) | Properties, static members, inheritance, delegation, operators, `this`, and `new this` |
| [10. Asynchronous tasks](learn/10-asynchronous-programming.md) | Async signatures, owned coroutine frames, cancellation, and task groups |

## Systems and games

| Chapter | You will learn |
| --- | --- |
| [11. Unsafe code, native libraries, and builds](learn/11-pointers-and-native-builds.md) | Pointers, manual memory, FFI, build modes, typed IR, and LLVM |
| [12. Type queries, annotations, and live objects](learn/12-reflection-and-annotations.md) | Custom `@` annotations, dispatch, `Name()`, `DerivedTypes()`, `for type`, and `Instances()` |
| [13. Standard library and game development](learn/13-standard-library-and-games.md) | Window and input, ECS, event queues, CFrame, time, saves, and module selection |
| [14. Project: build a small combat system](learn/14-combat-project.md) | Combine modules, mutable borrows, deterministic updates, and tests |

## Which compiler to use

The main lessons work with the [alpha.3 SDK](releases/v0.1.0-alpha.3.md). Sections labeled **Development build** use newer features and require a compiler built from the current source. The [implementation status](implementation-status.md) tracks platform and language limits. The [language specification](../spec/less_language_standard.md) describes the grammar and intended semantics.

## Keep learning

Use the exercises to check your mental model. Change one line, predict the outcome, and run the program or `--check`. When code acts differently from your prediction, identify the type of the expression and who owns its data before changing the syntax.

The course stays with the repository. See the [contributor guide](../CONTRIBUTING.md#maintaining-the-course) for how to update chapters and verify their examples when language behavior changes.

