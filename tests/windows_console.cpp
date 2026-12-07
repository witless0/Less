#include "less_console.hpp"
#include <cstring>

int main() {
#ifdef _WIN32
    using less_rt::console_detail::InputState;
    InputState state;
    wchar_t high[] = {0xD83D}, low[] = {0xDE80}, broken[] = {0xD800, L'A', 0xDC00};
    state.accept_utf16(high, 1);
    if (!state.pending.empty())
        return 1;
    state.accept_utf16(low, 1);
    auto rocket = reinterpret_cast<const char *>(u8"🚀");
    if (state.pending != rocket)
        return 2;
    state = InputState{};
    state.accept_utf16(broken, 3);
    if (state.pending != reinterpret_cast<const char *>(u8"�A�"))
        return 3;

    HANDLE previousOut = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE previousIn = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE output = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, 0, nullptr);
    if (output == INVALID_HANDLE_VALUE || input == INVALID_HANDLE_VALUE)
        return 4;
    if (!SetStdHandle(STD_OUTPUT_HANDLE, output) || !SetStdHandle(STD_INPUT_HANDLE, input))
        return 5;
    SetConsoleCursorPosition(output, {0, 0});
    const auto *text = reinterpret_cast<const std::uint8_t *>(u8"Привет");
    if (!less_game::console::ls_writeUtf8(text, 12))
        return 6;
    wchar_t actual[32];
    DWORD read = 0;
    // Buffer-cell width need not equal the number of UTF-16 units returned.
    if (!ReadConsoleOutputCharacterW(output, actual, 32, {0, 0}, &read) || read < 6 ||
        std::wstring(actual, 6) != L"Привет") {
        std::fprintf(stderr,"console readback: count=%lu error=%lu units=",read,GetLastError());
        for(DWORD i=0;i<read;++i)std::fprintf(stderr," %04X",static_cast<unsigned>(actual[i]));
        CONSOLE_SCREEN_BUFFER_INFO info{};GetConsoleScreenBufferInfo(output,&info);
        std::fprintf(stderr," cursor=%d,%d size=%d,%d\n",info.dwCursorPosition.X,info.dwCursorPosition.Y,info.dwSize.X,info.dwSize.Y);
        return 7;
    }
    std::string longText(16383, 'a');
    longText += rocket;
    longText += "tail";
    if (!less_game::console::ls_writeUtf8(reinterpret_cast<const std::uint8_t *>(longText.data()), longText.size()))
        return 8;

    FlushConsoleInputBuffer(input);
    std::wstring line(255, L'A');
    line += L"🚀\r";
    std::vector<INPUT_RECORD> events;
    for (wchar_t unit : line) {
        INPUT_RECORD event{};
        event.EventType = KEY_EVENT;
        event.Event.KeyEvent.bKeyDown = TRUE;
        event.Event.KeyEvent.wRepeatCount = 1;
        event.Event.KeyEvent.wVirtualKeyCode = unit == L'\r' ? VK_RETURN : VK_PACKET;
        event.Event.KeyEvent.uChar.UnicodeChar = unit;
        events.push_back(event);
        event.Event.KeyEvent.bKeyDown = FALSE;
        events.push_back(event);
    }
    DWORD written = 0;
    if (!WriteConsoleInputW(input, events.data(), static_cast<DWORD>(events.size()), &written) ||
        written != events.size())
        return 9;
    std::string received;
    for (;;) {
        int byte = less_game::console::ls_readByte();
        if (byte < 0)
            return 10;
        received.push_back(static_cast<char>(byte));
        if (byte == '\n')
            break;
        if (received.size() > 1024)
            return 11;
    }
    std::string expected(255, 'A');
    expected += rocket;
    expected += "\r\n";
    if (received != expected)
        return 12;
    SetStdHandle(STD_OUTPUT_HANDLE, previousOut);
    SetStdHandle(STD_INPUT_HANDLE, previousIn);
    CloseHandle(output);
    CloseHandle(input);
#endif
    std::puts("Windows Unicode console checks passed");
    return 0;
}
