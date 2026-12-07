# std.unicode и Unicode-консоль

Операции регистра UTF-8 string предоставляет std.text на основе Unicode 17.0.0: [правила](text.md). Это преобразование регистра, без case folding. Общие примитивы кодирования вынесены в std.internal.utf8; публичный API std.unicode сохранён.

Unicode-логика написана на Less в `library/std/unicode.les`. Класс `uString` владеет корректной UTF-8 последовательностью; обычный `string` остаётся произвольной последовательностью байтов. Индексы и размеры текстовых операций считаются в **кодовых точках**, а не в графемах или экранных колонках.

```text
import std.unicode;
import std.console;

uString text("Привет, мир! 🚀");
console.writeLine(text);
console.writeLine(text.byteCount());      # 26
console.writeLine(text.codePointCount()); # 14
```

## Кодирование и проверка

| Функция | Поведение |
| --- | --- |
| `isScalar(u32 value)` | Проверяет диапазон `0..10FFFF` с исключением суррогатов `D800..DFFF` |
| `decodeUTF8(string bytes, usize offset)` | Возвращает `DecodeResult { codePoint, nextByte, valid }` |
| `isValidUTF8(string bytes)` | Строгая проверка всей строки |
| `encodeUTF8(u32 value)` | Кодирует значение; недопустимое значение заменяется на U+FFFD |
| `sanitizeUTF8(string bytes)` | Заменяет некорректные максимальные подпоследовательности на U+FFFD (`�`) |
| `countCodePoints(string bytes)` | Считает кодовые точки с теми же правилами замены повреждений |
| `tryFromUTF8(string bytes)` | Возвращает `uString?`: null для некорректного UTF-8 |
| `isWhitespace(u32 value)` | Свойство White_Space Unicode 17.0 |

Декодер проверяет байты продолжения, минимальную длину кодирования, диапазон Unicode и запрет суррогатов. При смещении за концом `valid == false`, `nextByte == offset`; иначе декодер всегда продвигается вперёд.

## uString

Конструктор `uString(string bytes = "")` исправляет повреждённый ввод. Для строгого приёма используй `tryFromUTF8`. Класс поддерживает обычное уникальное владение Less. `as string` и `toUTF8()` возвращают владеющую копию байтов.

| Метод | Результат |
| --- | --- |
| `byteCount() const` | Размер в байтах |
| `codePointCount() const` | Число кодовых точек |
| `empty() const` | Пустая ли строка |
| `equals(uString other) const` | Побайтовое равенство UTF-8, без нормализации |
| `codePointAt(index) const` | `u32?`, null при неверном индексе |
| `toCodePoints() const` | Владеющий `u32[]` |
| `substring(first, count) const` | `uString?`, null при выходе за границы |
| `appendUTF8(string bytes)` | Добавляет текст, исправляя повреждённый UTF-8 |
| `append(uString other)` | Добавляет другую Unicode-строку без перемещения аргумента |
| `appendCodePoint(u32 value)` | Добавляет допустимую кодовую точку, иначе false без изменения |
| `insert(index, string bytes)` | Вставляет исправленный UTF-8; false при неверном индексе |
| `erase(first, count)` | Удаляет кодовые точки; false при неверном диапазоне |
| `replace(index, u32 value)` | Заменяет целую кодовую точку, в том числе на значение другой длины |

`substring`, `insert`, `erase` и `replace` сохраняют корректность UTF-8. Пустой диапазон в конце допустим, доступ к элементу за концом — нет. Вставка/удаление выполняются за O(n); поиск произвольной кодовой точки также O(n). `byteCount` работает за O(1). Графемные кластеры, нормализация, Unicode case folding и локализованная сортировка пока не реализованы. Например, `e` + комбинируемое ударение — две кодовые точки, хотя выглядит как одна буква.

Добавлены const-методы `find`, `contains`, `startsWith`, `endsWith`, `split`, `trim`, `replace(needle, replacement)` и парсеры `parseInt`, `parseFloat`, `parseDouble`, `parseBool`. `find` считает позиции по кодовым точкам, `split` возвращает `Array<uString>`, текстовый `replace` возвращает новую строку. Старый изменяющий `replace(index, u32)` сохранён. Для результатов `split` подключи `std.array`. Полные правила и примеры: [text.md](text.md).

Синтаксис `method(...) const` добавлен в компилятор, чтобы методы чтения можно было вызывать через неизменяемое заимствование объекта.

## Консоль

`std.console` использует `std.unicode` для проверки и исправления текста. Существующие функции сохранены:

```text
console.write("Привет!");
console.writeLine(42);
console.writeLine(text);         # uString или объект со string operator as()
string bytes = console.read();   # корректный UTF-8
uString line = console.readUnicode();
```

`write` и `writeLine` возвращают bool: успех записи. Строковые аргументы заимствуются без копирования параметра; другие типы форматируются через `as string`. `read`/`readUnicode` читают до LF, убирают завершающий CR в CRLF и исправляют повреждённый UTF-8. Отдельный CR внутри строки сохраняется. Пустая строка и EOF могут давать пустой результат; `eof()` и `inputError()` позволяют различить состояние потока. Кодировка повреждённых данных не считается ошибкой I/O — применяется замена U+FFFD.

На Windows интерактивный ввод/вывод использует `ReadConsoleW` и `WriteConsoleW` с преобразованием UTF-16 ↔ UTF-8. Ручное изменение `chcp` не требуется. Для перенаправленных файлов и каналов используются байты UTF-8 без BOM. Нативная граница находится в `include/less_console.hpp`; она подключается только программам, использующим функции консоли. На других системах предусмотрен байтовый stdio fallback, но основная проверенная платформа — Windows x64.

```powershell
.\build\lessc.exe examples\unicode.les -I library -o build\unicode.exe
.\build\unicode.exe
```

## Проверки и источники

Тест `tests/unicode.py` проверяет кодовые точки, редактирование, границы, NUL, сравнивает обработку ошибочного UTF-8 с Python, проверяет каналы и создаёт скрытую Windows-консоль для настоящих Wide API. В частности, проверяется суррогатная пара на границе входного буфера.

- [Unicode: правила UTF-8, раздел 3.9](https://www.unicode.org/versions/Unicode17.0.0/core-spec/chapter-3/)
- [Microsoft: Console I/O и перенаправленные handles](https://learn.microsoft.com/en-us/windows/console/high-level-console-input-and-output-functions)
- [Unicode: графемные кластеры](https://www.unicode.org/reports/tr29/)
