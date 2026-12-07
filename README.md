# Less compiler

Less — компилируемый язык для Windows x64. Компилятор принимает `.les`, `.lss` и `.less` и создаёт нативные `.exe` и `.obj`. [Быстрый старт для 0.1.0-alpha.3](docs/releases/v0.1.0-alpha.3.md) описывает SDK и совместимое расширение VS Code 0.4.0.

Публичная стандартная библиотека реализована на Less в `library/std`. Системные операции доступны собственной библиотеке через `extern "runtime.*"`. [Устройство и границы std](docs/standard-library.md).

**Это пока не полная реализация стандарта 1.7.** Работают основные конструкции, классы с перемещением и RAII, обобщённые типы, коллекции, модули и обработка ошибок. Task/async/await, defer, тестовые блоки и игровая библиотека реализованы; полный анализ времён жизни и точный ABI Less ещё требуют завершения. Полная таблица поддержки и отклонений находится в [docs/implementation-status.md](docs/implementation-status.md).

Для VS Code есть [расширение Less Programming Language](editors/vscode-less/README.md): подсказки, generics, стандартная библиотека, сигнатуры, навигация и проверки компилятором. Инструкции сборки VSIX находятся в документации расширения.

Сравнение с C++, проверяемая арифметика и диагностика аллокаций описаны в [документации по основе Less](docs/foundation.md).

[Игровая основа и API модулей](docs/game-development.md): окно Win32, ввод, фиксированный шаг, события, ECS, CFrame, контейнеры, HTTP, async и встроенные тесты. Пример: `examples/game.les`. [Критерии стабильной версии](docs/runtime-roadmap.md) отделяют рабочие возможности от незавершённых частей компилятора.

Готовый игровой пример: [IRON SECTOR](examples/doom/README.md), Doom-подобный шутер на Less с программным рендером, врагами, дверями и дробовиком. Запуск из PowerShell: `examples/doom/run.ps1`.

## Запустить уже собранный компилятор

Из папки проекта в PowerShell:

```powershell
.\build\lessc.exe examples\unicode.les -I library -o build\unicode.exe
.\build\unicode.exe
```

Ожидаемый вывод:

```text
Привет, мир! 🚀
Байт: 26, кодовых точек: 14
мир
```

После этого программа попросит ввести имя. [Unicode и консоль](docs/unicode.md) описывает UTF-8 API, обработку повреждённого текста и Windows-ввод/вывод. [Указатели](docs/pointers.md) объясняет T*, ссылки, срезы и unsafe.

```powershell
.\build\lessc.exe examples\core.les -o build\core.exe
.\build\core.exe
$LASTEXITCODE
```

`core.exe` возвращает код `60`. Пример объединяет рекурсию, обобщённую структуру, массив, срез, кортеж, nullable, лямбду и циклы.

[Возврат `this`](docs/this-return.md) позволяет объединять вызовы методов в цепочку без копирования объекта и без явного `return this;`. Пример: `examples/this_return.les`.

[Перегрузки и тернарное выражение](docs/overloads-and-conditionals.md): функции и методы с одинаковым именем, диагностика неоднозначности, `условие ? да : нет`. Пример: `examples/overloads.les`.

[Динамический массив `Array<T>`](docs/array.md) из `std.array` — библиотечная обёртка над `T[]` с индексацией, обходом, вместимостью, вставкой и удалением. Пример: `examples/array.les`.

[Работа с текстом](docs/text.md): поиск, split, trim, replace, parseInt/parseFloat/parseDouble/parseBool, методы `string` и Unicode-операции. Пример: `examples/text.les`.

[Generic-расширения](docs/extensions.md): параметры получателя и метода, специализации, `const`, ссылки на `this` и правила импорта. Пример: `examples/generic_extensions.les`.

[Низкоуровневая память](docs/pointers.md): сырые адреса, `null`, арифметика, байты, выделение через C ABI и ограничения реализации. Проверяемый пример: `examples/pointers_low_level.les`.

[`std.memory`](docs/memory.md): выровненное выделение, создание и уничтожение объектов с конструкторами и деструкторами. Пример: `examples/memory.les`.

[Алиасы типов](docs/type-aliases.md): `export type Vec2f = Vector2<float>;`, импорт, специализация generic-типов и навигация в редакторе.

## Собрать из исходников

Нужны CMake 3.20+, Ninja и GCC с поддержкой C++20 для Windows x64. Добавьте каталог `bin` своего MinGW-w64 в `PATH`, чтобы команды `g++`, `cmake` и `ninja` были доступны в PowerShell.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Рядом с `lessc.exe` должна оставаться вся папка `include`: CMake копирует runtime-заголовки автоматически. Для сборки Less-программ также нужен GCC. Исходники std находятся в `library` и подключаются через `-I library`; установленный SDK автоматически ищет библиотеку рядом с компилятором. Сборка установочного комплекта: `cmake --install build --prefix build/sdk`.

## Команды

[Семантический анализ и JSON API](docs/semantic-analysis.md): собственные проверки имён и типов, данные для VS Code и анализ несохранённого текста без запуска backend.

```powershell
# Проверить исходник, включая проверку типов backend-компилятором:
.\build\lessc.exe examples\core.les --check

# Получить объектный файл:
.\build\lessc.exe examples\core.les -c -o build\core.obj

# Посмотреть промежуточный C++:
.\build\lessc.exe examples\core.les --emit-cpp build\core.cpp

# Сохранить промежуточный код при сборке:
.\build\lessc.exe examples\core.les -o build\core.exe --keep-cpp

# Посмотреть токены:
.\build\lessc.exe examples\core.les --tokens

# Дополнительные каталоги модулей / нативные библиотеки:
.\build\lessc.exe main.les -I modules --link external.obj -o build\app.exe

.\build\lessc.exe --help
```

По умолчанию компилятор использует `-O2`. Флаг `-Os` оптимизирует размер, а `--lto` включает оптимизацию при линковке через GCC. Эти флаги можно сочетать. Для отладочной информации используй `-g`.

[Режимы нативной сборки](docs/native-build.md) описывают повторную сборку с `--incremental` и экспериментальный backend `--llvm`.

`--backend` выбирает совместимый с GCC C++20-компилятор. MSVC `cl.exe` не поддерживает используемые аргументы. LLVM API и собственный генератор инструкций пока не подключены.

## Как устроен проект

```text
исходник → UTF-8 / лексер → токены → парсер → AST
         → анализ и понижение конструкций → промежуточный C++20
         → GCC → машинный код / линковка → .exe или .obj
```

- `src/lexer.cpp` — UTF-8, комментарии, литералы, операторы и позиции ошибок.
- `src/parser.cpp` — синтаксический анализ, типы и приоритеты выражений.
- `src/compiler.hpp` — AST и общие структуры.
- `src/semantic.cpp` — разрешение имён и проверка типов; `src/analysis_json.cpp` — JSON API редактора.
- `src/emitter.cpp` — анализ владения, генерация типов и управляющего кода.
- `src/main.cpp` — CLI, загрузка модулей и запуск backend без командной оболочки.
- `include/less_runtime.hpp` — владельцы, контейнеры, nullable, арифметика и результаты ошибок.
- `spec/less_language_standard.md` — спецификация языка версии 1.7.

Функции и переменные модулей помещаются в отдельные пространства имён. Импорты загружаются от зависимостей к корневому файлу; циклы отклоняются. Неподдерживаемые возможности не следует считать реализованными только потому, что парсер узнаёт их синтаксис.

## Проверки

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure -j 1
```

Тесты собирают и запускают настоящие исполняемые файлы, проверяют коды завершения и ошибки компиляции. Используются в том числе пути с пробелами. Python нужен только для тестов.

Для CTest можно включить `BUILD_TESTING=ON` и при необходимости указать настоящий путь к `Python3_EXECUTABLE` при конфигурации CMake.

## Участие и лицензия

Порядок проверки изменений описан в [CONTRIBUTING.md](CONTRIBUTING.md). Компилятор, runtime, модули Less и расширение распространяются под [лицензией MIT](LICENSE). Формулы Euler в CFrame имеют отдельное уведомление в [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Лицензии сторонних компонентов расширения перечислены в [THIRD_PARTY_NOTICES.txt](editors/vscode-less/THIRD_PARTY_NOTICES.txt).
