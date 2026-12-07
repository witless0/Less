# Поиск, обработка текста и парсеры

Подключение:

```less
import std.text;
import std.array;   # Array<string> и Array<uString> для результатов split
import std.unicode; # если нужен uString
```

`std.text` предоставляет свободные функции для `string` и неизменяемые методы расширения. Обе формы эквивалентны:

```less
string source = "  one,two,,three  ";
string cleaned = trim(source);
string alsoCleaned = source.trim();

Array<string> parts = cleaned.split(",", false);
usize? position = cleaned.find("three");
string changed = cleaned.replace("two", "TWO");
```

Функции заимствуют строковые аргументы без копии параметра. `split`, `trim` и `replace` возвращают собственные значения; исходная строка не меняется. Результаты `split` не ссылаются на память исходной строки.

## Поиск в `string`

| Функция | Метод | Результат |
| --- | --- | --- |
| `find(source, needle, start = 0)` | `source.find(needle, start = 0)` | `usize?`: индекс первого совпадения или `null` |
| `contains(source, needle)` | `source.contains(needle)` | `bool` |
| `startsWith(source, prefix)` | `source.startsWith(prefix)` | `bool` |
| `endsWith(source, suffix)` | `source.endsWith(suffix)` | `bool` |

Индексы и `start` измеряются в байтах. Поиск чувствителен к регистру, поддерживает NUL и произвольные байты, включая повреждённый UTF-8. `find` использует KMP: O(n + m) времени и O(m) дополнительной памяти.

Пустой образец находится в `start`, если `start <= source.length()`. При `start > length()` результат всегда `null`. Пустые префикс и суффикс подходят любой строке, в том числе пустой. Непустой образец не находится после конца строки.

```less
usize? found = "abcabc".find("bc", 2); # 4
bool yes = "abc".contains("");         # true
```

## `split`, `trim`, `replace`

| Функция | Результат |
| --- | --- |
| `split(source, delimiter, keepEmpty = true)` | `Array<string>` |
| `trim(source)` | `string` |
| `replace(source, needle, replacement)` | `string` |

Все три доступны как методы: `source.split(...)`, `source.trim()`, `source.replace(...)`.

`split` воспринимает разделитель как целую последовательность байтов, а не набор символов или регулярное выражение. Совпадения выбираются слева направо и не перекрываются. По умолчанию пустые части сохраняются:

```less
Array<string> a = ",a,,b,".split(",");        # ["", "a", "", "b", ""]
Array<string> b = ",a,,b,".split(",", false); # ["a", "b"]
```

У пустой исходной строки результат — один пустой элемент при `keepEmpty = true` и пустой массив при `false`. Пустой разделитель не разбивает строку: получается один элемент с исходной строкой; для пустой строки и `keepEmpty = false` — пустой массив.

`string.trim()` удаляет только крайние ASCII-пробелы: `09..0D` и `20`. Внутренние пробелы и NUL сохраняются. Unicode-пробелы вроде NBSP здесь не удаляются: для них используй `uString.trim()`.

`replace` заменяет все неперекрывающиеся совпадения исходного образца. Вставленный текст повторно не просматривается. Пустая замена удаляет совпадения; пустой образец оставляет строку без изменений:

```less
string a = "aaaaa".replace("aa", "X"); # "XXa"
string b = "a".replace("a", "aa");     # "aa", без повторной замены
string c = "abc".replace("", "X");    # "abc"
```

Байтовые операции ничего не исправляют и не нормализуют. Например, образец из одного байта может совпасть с частью многобайтовой буквы; для текстовых операций используй `uString`.

## Unicode

У `uString` есть const-методы с теми же именами. `find` принимает начальный индекс и возвращает позицию **по кодовым точкам**, не по байтам и не по графемам:

```less
uString source("a🚀б🚀");
usize? first = source.find("🚀");     # 1
usize? next = source.find("🚀", 2);   # 3
```

`find`, `contains`, `startsWith`, `endsWith` и `split` принимают образец как `string` или `uString`. `split` возвращает `Array<uString>` и имеет те же правила `keepEmpty` и пустого разделителя. `replace` принимает два `string` либо два `uString`, возвращая новый `uString`. При смешивании типов явно преобразуй аргумент через `toUTF8()`.

```less
Array<uString> words = source.split("🚀", false);
uString changed = source.replace("🚀", "мир");
uString cleaned = source.trim();
```

Строковые образцы и замены сначала проходят `sanitizeUTF8`: повреждённые максимальные подпоследовательности заменяются U+FFFD. Результаты сохраняют корректный UTF-8. Нормализации, сравнения без регистра и графемного поиска нет.

`uString.trim()` использует 25 кодовых точек свойства [White_Space Unicode 17.0](https://www.unicode.org/Public/17.0.0/ucd/PropList.txt). U+200B и U+FEFF к ним не относятся и сохраняются. Для проверки одного значения доступна функция `isWhitespace(u32)` из `std.unicode`.

Существующий `replace(index, u32)` сохранён: он изменяет одну кодовую точку на месте и возвращает `bool`. Новый `replace(needle, replacement)` возвращает отдельную строку.

## Числа и bool

| Свободная функция | Метод `string` и `uString` | Результат |
| --- | --- | --- |
| `parseInt(source)` | `source.parseInt()` | `int?`, signed 32-bit |
| `parseFloat(source)` | `source.parseFloat()` | `float?`, binary32 |
| `parseDouble(source)` | `source.parseDouble()` | `double?`, binary64 |
| `parseBool(source)` | `source.parseBool()` | `bool?` |

Все парсеры убирают только крайние ASCII-пробелы. Требуется полное совпадение оставшегося ввода с форматом: `"12x"`, встроенный NUL, внутренние пробелы и не-ASCII цифры отклоняются. Неверный ввод возвращает `null`, без `throws`, завершения процесса и подстановки нуля.

`parseInt` принимает десятичные цифры и один необязательный знак `+`/`-`. Диапазон — от `-2147483648` до `2147483647`; переполнение проверяется до арифметики. Ведущие нули допустимы. Hex, binary, `_`, дробная часть и экспонента не принимаются.

`parseFloat` и `parseDouble` принимают десятичные формы вроде `1`, `1.`, `.5`, `-0.5`, `+1.25e-2`. Десятичный разделитель — точка, независимо от локали. Принимаются только конечные значения: NaN, infinity, hex float, переполнение и выход за нижнюю границу представимого диапазона возвращают `null`. Представимые субнормальные значения допустимы; знак отрицательного нуля сохраняется. Округление и проверка диапазона выполняются отдельно для `float` и `double` через `std::from_chars` на небольшой нативной границе.

`parseBool` принимает `true` и `false` без учёта ASCII-регистра. `1`, `0`, `yes`, `no` и произвольные слова не принимаются. Успешный `false` отличается от ошибки `null`.

```less
int? number = parseInt(" -42 ");         # -42
float? fraction = "1.25".parseFloat();  # 1.25
double? exponent = parseDouble("+1e2"); # 100
bool? enabled = parseBool("FALSE");     # false
int? invalid = parseInt("2147483648"); # null
```

Для Unicode-пробелов сначала явно вызови `uString.trim()`:

```less
uString input("　42　");
int? result = input.trim().parseInt(); # 42
```

Пример чтения:

```less
import std.text;
import std.console;

int main() {
    int? number = console.read().parseInt();
    if number != null {
        console.writeLine(number);
    } else {
        console.writeLine("Введите целое число в диапазоне int");
    }
    return 0;
}
```

## Substring, copy и изменяющие методы

Все методы подключаются через `import std.text;`. Методы чтения доступны на обычной строке, литерале и `const string`. Методы изменения требуют изменяемый lvalue-получатель. Обычный параметр `string source` — const-заимствование; для изменения нужен `&string source`.

| Метод | Результат | Исходная строка |
| --- | --- | --- |
| substring(start, count) | string | Сохраняется |
| substring(start) | string от start до конца | Сохраняется |
| copy() | Независимая string | Сохраняется |
| cut(start, count) / cut(start) | &string на получателя | Заменяется выбранной частью |
| toUpper() / toLower() | Новая string | Сохраняется |
| makeUpper() / makeLower() | &string на получателя | Меняется |
| isUpper() / isLower() | bool | Сохраняется |
| isUpperASCII() / isLowerASCII() | bool | Сохраняется |

Все методы также доступны свободными функциями с первым аргументом source. Изменяющие функции принимают `&string`. Const-получатель не меняет семантику метода: cut не имеет копирующей const-перегрузки. Результат substring/copy/toUpper/toLower становится const только при соответствующем объявлении переменной.

```less
string source = "abcdef";
string part = source.substring(1, 3); # bcd; source == abcdef
source.cut(1, 3).makeUpper();         # source == BCD

const string original = "Straße";
string upper = original.toUpper();   # STRASSE; original сохраняется
```

Индексы substring/cut — **байты**, как у find. Пустой диапазон в конце разрешён. Если start > length или count > length - start, программа завершается диагностикой runtime (код 70); count не обрезается автоматически. Для диапазонов по кодовым точкам используй `uString.substring`, возвращающий `uString?`. Байтовый substring может разрезать UTF-8; это допустимо для обычной string.

cut/makeUpper/makeLower возвращают заимствование исходного объекта string. Сохранённая ссылка требует живого владельца. Изменение содержимого может инвалидировать прежние срезы байтов; проверки компилятора частичны, общие ограничения lifetime сохраняются.

## Регистр Unicode 17.0.0

isUpper/isLower используют свойства Uppercase, Lowercase и Cased. Требуется хотя бы одна кодовая точка, имеющая регистр; все такие точки должны иметь нужный регистр. Цифры, пробелы и emoji без регистра игнорируются. Поэтому `"ABC123!".isUpper()` — true, а `"123".isUpper()` и `"".isLower()` — false. Titlecase-буква `ǅ` не удовлетворяет ни одной проверке.

ASCII-варианты допускают только байты 00..7F и требуют хотя бы одну соответствующую букву. Не-ASCII байт делает результат false.

Преобразования используют полные независимые от локали Unicode case mappings: ß → SS, ﬃ → FFI, İ → i + U+0307. Для греческой Σ учитывается контекст конечной сигмы по исходной строке. Нормализация, case folding и настройки турецкой/литовской локали сюда не входят.

Повреждённый UTF-8 возвращает false из Unicode-проверок регистра. toUpper/toLower и изменяющие варианты завершаются диагностикой вместо неявного исправления. Результат формируется до присваивания изменяемому получателю.

Общие примитивы UTF-8 находятся в `std.internal.utf8`. Таблицы `std.internal.unicode_case` генерируются из официальных UnicodeData.txt, SpecialCasing.txt и DerivedCoreProperties.txt версии 17.0.0. Генератор `tools/generate_unicode_case.py` проверяет SHA-256 из `tools/unicode-17.0.0-sha256.json`. Для регенерации: `py -3 tools/generate_unicode_case.py --download`; для проверки: `py -3 tools/generate_unicode_case.py --check`.

Обычная сборка не требует сети или Python: таблицы входят в исходники. Источники: [Unicode UCD 17.0](https://www.unicode.org/Public/17.0.0/ucd/), [SpecialCasing](https://www.unicode.org/Public/17.0.0/ucd/SpecialCasing.txt). Unicode License V3 включена в THIRD_PARTY_NOTICES.md.

Проверки: `tests/string_extensions.py` — копирование, ссылки, const, диапазоны, Unicode oracle, новые символы UCD 17 и повреждённый UTF-8. Пример: [string_extensions.les](../examples/string_extensions.les). match/regex пока не добавляются; поиск выполняют find/contains.

## Файлы и проверка

Алгоритмы и парсеры int/bool находятся в `library/std/text.les`. Unicode-методы — в `library/std/unicode.les`. `include/less_text.hpp` содержит только нативное преобразование float/double; CMake копирует его рядом с другими runtime-заголовками.

`tests/text_ops.py` проверяет байтовые операции по Python oracle, правила пустых строк/образцов/разделителей, NUL, Unicode-пробелы, исправление UTF-8, конечность, округление и границы чисел, а также разбор консольного ввода и EOF. Рабочий пример: [examples/text.les](../examples/text.les).
