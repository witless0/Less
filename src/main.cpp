#include "compiler.hpp"
#include "semantic.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <system_error>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <windows.h>
// shellapi requires the Windows type declarations above.
#include <shellapi.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
namespace less {
static constexpr std::string_view sourceExtensions[]{".les", ".lss", ".less"};
struct Options {
    fs::path input, output, emitCpp, emitIR, emitLLVM, emitDeps, emitBuildInfo;
    std::vector<fs::path> roots;
    std::vector<std::string> linkArgs, programArgs;
    std::string backend, optimization = "-O2";
    bool check = false, object = false, tokens = false, keep = false, debug = false;
    bool analyzeJson = false, sourceStdin = false, test = false, allocationStats = false;
    bool lto = false, llvm = false, incremental = false, execute = false, denyUnsafe = false;
};
static void help() {
    std::cout << "Less compiler 0.1.0 (experimental, C++ native backend)\n"
                 "Usage: lessc source.les [-o program.exe] [options]\n"
                 "  -c                    Emit a native object file\n"
                 "  --check               Parse and type-check without linking\n"
                 "  --deny-unsafe         Reject unsafe blocks and declarations in all loaded Less modules\n"
                 "  --test / test         Build and run isolated test blocks\n"
                 "  --tokens              Print lexer output\n"
                 "  --analyze-json        Analyze source and emit semantic JSON without backend\n"
                 "  --source-stdin        Read root source from stdin (with --analyze-json)\n"
                 "  --emit-ir FILE        Emit typed control-flow IR without backend\n"
                 "  --emit-deps FILE      Write the resolved Less module graph as JSON\n"
                 "  --emit-llvm FILE      Emit experimental LLVM IR without invoking Clang\n"
                 "  --llvm                Build with the experimental scalar LLVM backend\n"
                 "  --emit-cpp FILE       Emit intermediate C++ without invoking backend\n"
                 "  --keep-cpp            Keep intermediate next to the output\n"
                 "  --backend PATH        Native compiler (g++ by default, clang with --llvm)\n"
                 "  -I DIRECTORY          Add a Less module search root\n"
                 "  --link FILE           Link a native object or library\n"
                 "  -O0 / -O1 / -O2 / -O3 / -Os Select native optimization (default: -O2)\n"
                 "  --lto                 Enable native link-time optimization\n"
                 "  --incremental         Reuse cached native C++ objects for this output\n"
                 "  --emit-build-info FILE Write timings and cache status for an incremental build\n"
                 "  --run [-- ARGS...]    Run the built executable and return its exit code\n"
                 "  --allocation-stats    Count owner and raw heap allocations per thread\n"
                 "  -g                    Emit debug information\n"
                 "  --help / --version\n";
}
static Options options(int argc, char **argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (++i >= argc)
                throw std::runtime_error("missing value for " + a);
            return argv[i];
        };
        if (a == "--help" || a == "-h") {
            help();
            std::exit(0);
        } else if (a == "--version") {
            std::cout << "lessc " LESS_VERSION "\n";
            std::exit(0);
        } else if (a == "-o")
            o.output = textPath(value());
        else if (a == "--emit-cpp")
            o.emitCpp = textPath(value());
        else if (a == "--emit-ir")
            o.emitIR = textPath(value());
        else if (a == "--emit-deps")
            o.emitDeps = textPath(value());
        else if (a == "--emit-build-info")
            o.emitBuildInfo = textPath(value());
        else if (a == "--emit-llvm")
            o.emitLLVM = textPath(value());
        else if (a == "--backend")
            o.backend = value();
        else if (a == "--link")
            o.linkArgs.push_back(value());
        else if (a == "-I")
            o.roots.push_back(textPath(value()));
        else if (a.starts_with("-I") && a.size() > 2)
            o.roots.push_back(textPath(a.substr(2)));
        else if (a == "--test" || (a == "test" && o.input.empty()))
            o.test = true;
        else if (a == "--deny-unsafe")
            o.denyUnsafe = true;
        else if (a == "--check")
            o.check = true;
        else if (a == "--analyze-json")
            o.analyzeJson = true;
        else if (a == "--source-stdin")
            o.sourceStdin = true;
        else if (a == "--tokens")
            o.tokens = true;
        else if (a == "--allocation-stats")
            o.allocationStats = true;
        else if (a == "--keep-cpp")
            o.keep = true;
        else if (a == "-c")
            o.object = true;
        else if (a == "-g")
            o.debug = true;
        else if (a == "--lto")
            o.lto = true;
        else if (a == "--llvm")
            o.llvm = true;
        else if (a == "--incremental")
            o.incremental = true;
        else if (a == "--run" || (a == "run" && o.input.empty()))
            o.execute = true;
        else if (a == "--" && o.execute) {
            for (++i; i < argc; ++i)
                o.programArgs.push_back(argv[i]);
            break;
        }
        else if (a == "-O0" || a == "-O1" || a == "-O2" || a == "-O3" || a == "-Os")
            o.optimization = a;
        else if (a.starts_with('-'))
            throw std::runtime_error("unknown option: " + a);
        else if (o.input.empty())
            o.input = textPath(a);
        else
            throw std::runtime_error("only one root source file is accepted");
    }
    if (o.input.empty())
        throw std::runtime_error("no input file; use --help");
    if (o.execute && (o.check || o.object || o.test || o.tokens || o.analyzeJson ||
                      !o.emitCpp.empty() || !o.emitIR.empty() || !o.emitLLVM.empty()))
        throw std::runtime_error("--run requires an executable build");
    if (o.sourceStdin && !o.analyzeJson)
        throw std::runtime_error("--source-stdin requires --analyze-json");
    if (o.test && (o.check || o.object || o.analyzeJson || !o.emitCpp.empty() || !o.emitIR.empty()))
        throw std::runtime_error("test mode cannot be combined with check, object, analysis or emit-cpp");
    if ((o.llvm || !o.emitLLVM.empty()) &&
        (o.test || o.analyzeJson || o.tokens || o.keep || o.allocationStats || o.debug || o.lto ||
         !o.emitCpp.empty() || !o.emitIR.empty() || o.incremental))
        throw std::runtime_error("LLVM mode supports scalar native builds, --check, -c and --emit-llvm");
    if (o.incremental && (o.check || o.analyzeJson || o.tokens || o.keep || o.test ||
                          !o.emitCpp.empty() || !o.emitIR.empty()))
        throw std::runtime_error("--incremental requires a native C++ executable or object build");
    if (!o.emitBuildInfo.empty() && !o.incremental)
        throw std::runtime_error("--emit-build-info requires --incremental");
    if (o.backend.empty())
        o.backend = o.llvm ? "clang" : "g++";
    o.input = fs::absolute(o.input).lexically_normal();
    auto extension = pathText(o.input.extension());
    if (std::find(std::begin(sourceExtensions), std::end(sourceExtensions), extension) ==
        std::end(sourceExtensions))
        throw std::runtime_error("source extension must be .les, .lss or .less");
    if (o.output.empty())
        o.output = o.input.stem().native() + std::filesystem::path(o.object ? ".obj"
                                                                   : o.test ? "_tests.exe"
                                                                            : ".exe")
                                                 .native();
    o.output = fs::absolute(o.output).lexically_normal();
    if (o.output == o.input)
        throw std::runtime_error("output must not overwrite the source file");
    o.roots.insert(o.roots.begin(), o.input.parent_path());
    return o;
}
static int run(const std::vector<std::string> &args, const fs::path &workingDirectory = {}) {
    std::vector<const char *> ptrs;
    for (auto &a : args)
        ptrs.push_back(a.c_str());
    ptrs.push_back(nullptr);
#ifdef _WIN32
    // CreateProcess receives a command line, not argv. Quote using the Windows CRT
    // backslash rules, including trailing backslashes and embedded double quotes.
    std::wstring command;
    for (const auto &arg : args) {
        if (!command.empty())
            command += L' ';
        command += L'"';
        std::size_t slashes = 0;
        for (wchar_t c : textPath(arg).wstring()) {
            if (c == L'\\') {
                ++slashes;
                continue;
            }
            command.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            slashes = 0;
            command += c;
        }
        command.append(slashes * 2, L'\\');
        command += L'"';
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                        workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
                        &startup, &process))
        throw std::runtime_error("could not start backend '" + args[0] + "' (Windows error " +
                                 std::to_string(GetLastError()) + "); check PATH or --backend");
    CloseHandle(process.hThread);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD result = 1;
    GetExitCodeProcess(process.hProcess, &result);
    CloseHandle(process.hProcess);
    return static_cast<int>(result);
#else
    auto pid = fork();
    if (pid < 0)
        throw std::runtime_error("cannot spawn backend");
    if (pid == 0) {
        if (!workingDirectory.empty() && chdir(workingDirectory.c_str()) != 0)
            _exit(127);
        execvp(ptrs[0], const_cast<char *const *>(ptrs.data()));
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0)
        throw std::runtime_error("cannot wait for backend");
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}
static int runOutput(const Options &opts) {
    if (!opts.execute)
        return 0;
    std::vector<std::string> args{pathText(opts.output)};
    args.insert(args.end(), opts.programArgs.begin(), opts.programArgs.end());
    std::cout.flush();
    return run(args);
}
static fs::path executablePath(const char *argv0) {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768);
    auto n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n)
        return fs::path(std::wstring(buffer.data(), n));
#elif defined(__linux__)
    std::error_code ec;
    auto p = fs::read_symlink("/proc/self/exe", ec);
    if (!ec)
        return p;
#endif
    return fs::absolute(argv0);
}
class Loader {
    Options &opts;
    Analysis &analysis;
    std::set<fs::path> loaded, active;
    std::map<fs::path, std::string> names;

  public:
    std::vector<Module> modules;
    explicit Loader(Options &o, Analysis &a) : opts(o), analysis(a) {}
    fs::path resolve(const D &d) {
        std::string relative = d->name;
        for (auto &c : relative)
            if (c == '.')
                c = fs::path::preferred_separator;
        for (auto &root : opts.roots)
            for (auto ext : sourceExtensions) {
                auto p = root / (relative + std::string(ext));
                if (fs::is_regular_file(p))
                    return p;
            }
        throw Diagnostic(d->loc, "module not found: " + d->name);
    }
    void load(fs::path path, const std::string &name) {
        path = fs::weakly_canonical(path);
        if (active.contains(path))
            throw Diagnostic({pathText(path), 1, 1}, "cyclic module import");
        if (loaded.contains(path)) {
            if (names[path] != name)
                throw Diagnostic({pathText(path), 1, 1}, "same file imported under different module names");
            return;
        }
        active.insert(path);
        names[path] = name;
        auto source = opts.sourceStdin && name == "__root"
                          ? std::string(std::istreambuf_iterator<char>(std::cin), {})
                          : readFile(path);
        analysis.sources[pathText(path)] = source;
        Module m{pathText(path), name, Parser(lex(source, pathText(path))).program()};
        for (auto &d : m.declarations)
            if (d->kind == Decl::Import) {
                const auto dependency = fs::weakly_canonical(resolve(d));
                const bool sibling = d->name.find('.') == std::string::npos &&
                                     dependency.parent_path() == path.parent_path();
                if (!d->wildcard && d->importedNames.empty())
                    d->importQualifier = d->alias.empty() ? (sibling ? "." : "") + d->name : d->alias;
                else
                    d->importQualifier = d->alias;
                load(dependency, d->name);
            }
        active.erase(path);
        loaded.insert(path);
        modules.push_back(std::move(m));
    }
};
static void write(const fs::path &file, const std::string &text) {
    if (!file.parent_path().empty())
        fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    if (!out)
        throw std::runtime_error("cannot write: " + pathText(file));
    out << text;
    if (!out)
        throw std::runtime_error("write failed: " + pathText(file));
}
class CacheLock {
#ifdef _WIN32
    HANDLE handle;
#else
    int handle;
#endif

  public:
    explicit CacheLock(const fs::path &file) {
#ifdef _WIN32
        handle =
            CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
#else
        handle = open(file.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (handle >= 0 && flock(handle, LOCK_EX | LOCK_NB) != 0) {
            close(handle);
            handle = -1;
        }
        if (handle < 0)
#endif
            throw std::runtime_error("cannot lock native build cache: " + pathText(file.parent_path()));
    }
    CacheLock(const CacheLock &) = delete;
    CacheLock &operator=(const CacheLock &) = delete;
    ~CacheLock() {
#ifdef _WIN32
        CloseHandle(handle);
#else
        close(handle);
#endif
    }
};
static fs::path findBackend(const std::string &name) {
    auto path = textPath(name);
    if (path.has_parent_path() && fs::is_regular_file(path))
        return fs::canonical(path);
#ifdef _WIN32
    std::vector<wchar_t> found(32768);
    DWORD length =
        SearchPathW(nullptr, path.c_str(), L".exe", static_cast<DWORD>(found.size()), found.data(), nullptr);
    if (length && length < found.size())
        return fs::canonical(fs::path(found.data()));
#else
    if (auto value = std::getenv("PATH")) {
        std::istringstream paths(value);
        for (std::string directory; std::getline(paths, directory, ':');) {
            auto candidate = textPath(directory) / path;
            if (fs::is_regular_file(candidate) && access(candidate.c_str(), X_OK) == 0)
                return fs::canonical(candidate);
        }
    }
#endif
    throw std::runtime_error("could not resolve native backend '" + name + "'; check PATH or --backend");
}
static int runNative(const std::vector<std::string> &args) {
#ifdef _WIN32
    const auto wide = [](std::string_view arg) {
        return std::any_of(arg.begin(), arg.end(), [](unsigned char c) { return c >= 128; });
    };
    if (std::any_of(args.begin() + 1, args.end(), wide) || wide(pathText(fs::current_path()))) {
        struct Staging {
            fs::path path;
            ~Staging() {
                std::error_code error;
                if (!path.empty())
                    fs::remove_all(path, error);
            }
        } staging;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        auto directory = fs::temp_directory_path() /
                         ("less-native-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(stamp));
        if (!fs::create_directory(directory))
            throw std::runtime_error("could not create native backend staging directory");
        staging.path = directory;
        auto command = args;
        command.front() = pathText(findBackend(command.front()));
        fs::path output, stagedOutput;
        for (std::size_t index = 1; index < command.size(); ++index) {
            const bool isOutput = args[index - 1] == "-o";
            const bool isInclude = args[index - 1] == "-I";
            if (!isOutput && !isInclude && command[index].starts_with('-'))
                continue;
            const auto path = fs::absolute(textPath(command[index]));
            if (isOutput) {
                output = path;
                if (std::find(args.begin(), args.end(), "-E") != args.end())
                    stagedOutput = "result.ii";
                else if (std::find(args.begin(), args.end(), "-c") != args.end())
                    stagedOutput = "result.obj";
                else
                    stagedOutput = "result.exe";
                command[index] = pathText(stagedOutput);
            } else if (isInclude || fs::exists(path)) {
                if (!wide(pathText(path))) {
                    command[index] = pathText(path);
                    continue;
                }
                auto name = "input-" + std::to_string(index);
                if (!isInclude)
                    name += pathText(path.extension());
                if (isInclude)
                    fs::copy(path, directory / name, fs::copy_options::recursive);
                else
                    fs::copy_file(path, directory / name);
                command[index] = name;
            }
        }
        const auto status = run(command, directory);
        if (!status && !output.empty() &&
            !MoveFileExW((directory / stagedOutput).c_str(), output.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("could not publish native output (Windows error " +
                                     std::to_string(GetLastError()) + ")");
        return status;
    }
#endif
    return run(args);
}
static int buildIncrementally(const Options &opts, const std::string &cpp,
                              std::vector<std::string> compileArgs, std::vector<std::string> linkArgs) {
    auto directory = opts.output;
    directory += ".less-cache";
    fs::create_directories(directory);
    CacheLock lock(directory / "lock");
    const auto source = directory / "unit.cpp", preprocessed = directory / "unit.ii";
    struct Entry {
        fs::path input, flags, object;
        bool ready() const {
            return fs::is_regular_file(input) && fs::is_regular_file(flags) && fs::is_regular_file(object);
        }
    };
    auto backend = findBackend(opts.backend);
    compileArgs.front() = pathText(backend);
    std::ostringstream key;
    key << "less-native-object-v2\n"
        << fs::last_write_time(backend).time_since_epoch().count() << '\n'
        << fs::file_size(backend) << '\n'
        << pathText(fs::current_path()) << '\n';
    for (auto variable : {"PATH", "GCC_EXEC_PREFIX", "COMPILER_PATH", "SOURCE_DATE_EPOCH"})
        if (auto value = std::getenv(variable))
            key << variable << '=' << value << '\n';
    for (const auto &arg : compileArgs)
        key << arg.size() << ' ' << arg << '\n';
    const auto started = std::chrono::steady_clock::now();
    write(source, cpp);
    auto preprocessArgs = compileArgs;
    preprocessArgs.insert(preprocessArgs.end(), {"-E", pathText(source), "-o", pathText(preprocessed)});
    if (runNative(preprocessArgs))
        throw std::runtime_error("native preprocessing failed; C++ retained at " + pathText(source));
    const auto preprocessedAt = std::chrono::steady_clock::now();
    const auto input = readFile(preprocessed);
    std::uint64_t hash = 14695981039346656037ull;
    for (unsigned char byte : input)
        hash = (hash ^ byte) * 1099511628211ull;
    key << hash << '\n' << input.size() << '\n';
    const auto stamp = key.str();
    Entry selected;
    bool foundVacant = false, hit = false;
    fs::file_time_type oldest = fs::file_time_type::max();
    for (int slot = 0; slot < 4; ++slot) {
        const auto prefix = "entry-" + std::to_string(slot);
        Entry entry{directory / (prefix + ".ii"), directory / (prefix + ".flags"),
                    directory / (prefix + ".obj")};
        if (entry.ready()) {
            if (readFile(entry.flags) == stamp && readFile(entry.input) == input) {
                selected = entry;
                hit = true;
                break;
            }
            const auto lastUsed = fs::last_write_time(entry.flags);
            if (!foundVacant && (selected.flags.empty() || lastUsed < oldest)) {
                selected = entry;
                oldest = lastUsed;
            }
        } else if (!foundVacant) {
            selected = entry;
            foundVacant = true;
        }
    }
    const auto cacheAt = std::chrono::steady_clock::now();
    if (!hit) {
        const auto pending = directory / "pending.obj";
        fs::remove(pending);
        compileArgs.insert(compileArgs.end(),
                           {"-x", "c++-cpp-output", "-c", pathText(preprocessed), "-o", pathText(pending)});
        if (runNative(compileArgs))
            throw std::runtime_error("native compilation failed; C++ retained at " + pathText(source));
        // Publish the stamp last so a partial replacement never looks like a cache hit.
        fs::remove(selected.flags);
        fs::remove(selected.input);
        fs::remove(selected.object);
        fs::rename(preprocessed, selected.input);
        fs::rename(pending, selected.object);
        write(selected.flags, stamp);
    } else {
        fs::last_write_time(selected.flags, fs::file_time_type::clock::now());
        fs::remove(preprocessed);
    }
    const auto compiledAt = std::chrono::steady_clock::now();

    std::cout << (hit ? "Reused native object\n" : "Compiled native object\n");
    int status = 0;
    if (opts.object) {
        auto staged = directory / "publish.obj";
        fs::remove(staged);
        fs::copy_file(selected.object, staged);
#ifdef _WIN32
        if (!MoveFileExW(staged.c_str(), opts.output.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("could not publish native object (Windows error " +
                                     std::to_string(GetLastError()) + ")");
#else
        fs::rename(staged, opts.output);
#endif
    } else {
        linkArgs.insert(linkArgs.begin(), {pathText(backend), pathText(selected.object)});
        status = runNative(linkArgs);
    }
    if (status == 0 && !opts.emitBuildInfo.empty()) {
        const auto finished = std::chrono::steady_clock::now();
        const auto milliseconds = [](auto begin, auto end) {
            return std::chrono::duration<double, std::milli>(end - begin).count();
        };
        std::ostringstream report;
        report << "{\"schemaVersion\":1,\"cache\":\"" << (hit ? "hit" : "miss")
               << "\",\"preprocessMs\":" << milliseconds(started, preprocessedAt)
               << ",\"cacheLookupMs\":" << milliseconds(preprocessedAt, cacheAt)
               << ",\"compileMs\":" << (hit ? 0 : milliseconds(cacheAt, compiledAt))
               << ",\"linkOrPublishMs\":" << milliseconds(compiledAt, finished) << "}\n";
        write(opts.emitBuildInfo, report.str());
    }
    return status;
}
static int buildLLVM(const Options &opts, Analysis &analysis) {
    auto ir = llvmIR(analysis, opts.optimization != "-O0");
    if (!opts.emitLLVM.empty()) {
        auto destination = fs::absolute(opts.emitLLVM).lexically_normal();
        if (destination == opts.input)
            throw std::runtime_error("LLVM intermediate must not overwrite source");
        write(destination, ir);
        return 0;
    }
    if (opts.check) {
        std::cout << "Checked " << pathText(opts.input) << '\n';
        return 0;
    }
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto temporary = fs::temp_directory_path() / ("less-" + std::to_string(stamp) + ".ll");
    write(temporary, ir);
    fs::create_directories(opts.output.parent_path());
    std::vector<std::string> args{
        opts.backend, opts.optimization,    "-Wno-override-module", pathText(temporary),
        "-o",         pathText(opts.output)};
    if (opts.object)
        args.push_back("-c");
    else {
#ifdef _WIN32
        args.push_back("-static");
#endif
        args.insert(args.end(), opts.linkArgs.begin(), opts.linkArgs.end());
    }
    if (runNative(args)) {
        std::cerr << "lessc: LLVM backend failed; intermediate retained at " << pathText(temporary) << '\n';
        return 1;
    }
    std::error_code ec;
    fs::remove(temporary, ec);
    std::cout << "Built " << pathText(opts.output) << '\n';
    return runOutput(opts);
}
int compile(int argc, char **argv) {
    auto opts = options(argc, argv);
    auto bundledLibrary = executablePath(argv[0]).parent_path() / "library";
    if (fs::is_directory(bundledLibrary))
        opts.roots.push_back(bundledLibrary);
#ifdef _WIN32
    if (opts.sourceStdin)
        _setmode(_fileno(stdin), _O_BINARY);
#endif
    if (opts.tokens) {
        for (auto &t : lex(readFile(opts.input), pathText(opts.input)))
            std::cout << t.loc.line << ":" << t.loc.column << "  " << t.text << "\n";
        return 0;
    }
    Analysis analysis;
    Loader loader(opts, analysis);
    try {
        loader.load(opts.input, "__root");
    } catch (const Diagnostic &e) {
        if (!opts.analyzeJson)
            throw;
        analysis.error(e.location, e.what(), "S_PARSE");
        analysis.complete = false;
        std::cout << analysis.json() << "\n";
        return 1;
    } catch (const std::exception &e) {
        if (!opts.analyzeJson)
            throw;
        analysis.error({pathText(opts.input), 1, 1}, e.what(), "S_IO");
        analysis.complete = false;
        std::cout << analysis.json() << "\n";
        return 1;
    }
    if (!opts.emitBuildInfo.empty()) {
        const auto destination = fs::weakly_canonical(opts.emitBuildInfo);
        const auto isDestination = [&](const fs::path &path) {
            std::error_code ec;
            return fs::weakly_canonical(path) == destination || fs::equivalent(destination, path, ec);
        };
        if (isDestination(opts.output) ||
            (!opts.emitDeps.empty() && isDestination(opts.emitDeps)) ||
            std::any_of(loader.modules.begin(), loader.modules.end(),
                        [&](const Module &module) { return isDestination(textPath(module.path)); }) ||
            std::any_of(opts.linkArgs.begin(), opts.linkArgs.end(),
                        [&](const std::string &file) { return isDestination(textPath(file)); }))
            throw std::runtime_error("build report must not overwrite source, dependencies, or native output");
        auto directory = opts.output;
        directory += ".less-cache";
        const auto relative = destination.lexically_relative(fs::weakly_canonical(directory));
        if (!relative.empty() && *relative.begin() != "..")
            throw std::runtime_error("build report must be outside the native cache directory");
    }
    if (!opts.emitDeps.empty()) {
        auto destination = fs::weakly_canonical(opts.emitDeps);
        const bool overwritesSource = std::any_of(loader.modules.begin(), loader.modules.end(), [&](const Module &module) {
            std::error_code ec;
            return fs::equivalent(destination, textPath(module.path), ec);
        });
        if (overwritesSource ||
            destination == fs::weakly_canonical(opts.output))
            throw std::runtime_error("dependency graph must not overwrite source or build output");
        write(destination, dependencyJson(loader.modules));
    }
    if (!opts.test && !opts.analyzeJson)
        for (auto &module : loader.modules)
            std::erase_if(module.declarations, [](D d) { return d->has("__test"); });
    Emitter emitter(loader.modules);
    emitter.testMode = opts.test;
    try {
        SemanticAnalyzer(emitter, analysis, opts.denyUnsafe).run();
    } catch (const Diagnostic &e) {
        analysis.error(e.location, e.what(), e.code.empty() ? "S_TYPE" : e.code, {}, 1, e.notes);
        analysis.complete = false;
    }
    auto ir = !analysis.hasErrors() ? typedIR(analysis, !opts.emitIR.empty()) : "";
    if (opts.analyzeJson) {
        if (!analysis.hasErrors()) {
            try {
                // Reuse the remaining ownership checks during lowering. This is
                // in-memory only; editing never launches the native backend.
                emitter.emit();
            } catch (const Diagnostic &e) {
                analysis.error(e.location, e.what(), e.code.empty() ? "S_LOWERING" : e.code, {}, 1, e.notes);
                analysis.complete = false;
            }
        }
        if (!loader.modules.empty())
            diagnoseWarnings(analysis, loader.modules.back());
        std::cout << analysis.json() << "\n";
        return analysis.hasErrors() ? 1 : 0;
    }
    for (const auto &issue : analysis.diagnostics)
        if (issue.severity == 1)
            throw Diagnostic(issue.loc, issue.message, issue.code);
    if (opts.check && !loader.modules.empty()) {
        diagnoseWarnings(analysis, loader.modules.back());
        for (const auto &issue : analysis.diagnostics)
            if (issue.severity == 2)
                std::cerr << issue.loc.file << ':' << issue.loc.line << ':' << issue.loc.column
                          << ": warning: " << issue.message << '\n';
    }
    if (opts.llvm || !opts.emitLLVM.empty())
        return buildLLVM(opts, analysis);
    if (!opts.emitIR.empty()) {
        auto dest = fs::absolute(opts.emitIR).lexically_normal();
        if (dest == opts.input)
            throw std::runtime_error("IR must not overwrite source");
        write(dest, ir);
        return 0;
    }
    auto cpp = emitter.emit();
    if (opts.allocationStats)
        cpp.insert(0, "#define LESS_ALLOCATION_STATS 1\n");
    if (!opts.emitCpp.empty()) {
        auto dest = fs::absolute(opts.emitCpp).lexically_normal();
        if (dest == opts.input)
            throw std::runtime_error("intermediate must not overwrite source");
        write(dest, cpp);
        std::cout << "Emitted " << pathText(dest) << "\n";
        return 0;
    }
    auto runtime = executablePath(argv[0]).parent_path() / "include";
    if (!fs::is_regular_file(runtime / "less_runtime.hpp"))
        throw std::runtime_error("missing compiler support header: " + pathText(runtime) +
                                 "/less_runtime.hpp");
    auto temp = opts.output;
    temp += ".generated.cpp";
    if (!opts.keep) {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        temp = fs::temp_directory_path() / ("less-" + std::to_string(stamp) + ".cpp");
    }
    if (!opts.output.parent_path().empty())
        fs::create_directories(opts.output.parent_path());
    std::vector<std::string> args = {opts.backend,
                                     "-std=c++20",
                                     opts.optimization,
                                     "-fwrapv",
                                     "-fno-exceptions",
                                     "-fno-rtti",
                                     "-finput-charset=UTF-8",
                                     "-fexec-charset=UTF-8",
                                     "-Werror=return-type",
                                     "-Werror=return-local-addr",
                                     "-fmax-errors=8",
                                     "-I",
                                     pathText(runtime)};
    std::vector<std::string> linkArgs;
#ifdef _WIN32
    linkArgs.push_back("-static");
#endif
    if (opts.debug) {
        args.push_back("-g");
        if (opts.incremental)
            linkArgs.push_back("-g");
    }
    if (!opts.check && opts.lto) {
        args.push_back("-flto");
        if (opts.incremental)
            linkArgs.insert(linkArgs.end(), {"-flto", opts.optimization});
    }
#if defined(_WIN32) || defined(__linux__)
    if (!opts.check && opts.optimization == "-Os") {
        args.push_back("-ffunction-sections");
        args.push_back("-fdata-sections");
        if (!opts.object)
            linkArgs.push_back("-Wl,--gc-sections");
    }
#endif
#ifdef _WIN32
    if (!opts.check && !opts.object &&
        std::any_of(loader.modules.begin(), loader.modules.end(), [](const Module &module) {
            return std::any_of(module.declarations.begin(), module.declarations.end(),
                               [](D d) { return d->nativeModule == "platform"; });
        }))
        linkArgs.insert(linkArgs.end(), {"-lwinhttp", "-lshell32", "-luser32", "-lgdi32", "-lwinmm"});
#endif
    if (opts.check)
        args.push_back("-fsyntax-only");
    else {
        linkArgs.push_back("-o");
        linkArgs.push_back(pathText(opts.output));
        linkArgs.insert(linkArgs.end(), opts.linkArgs.begin(), opts.linkArgs.end());
    }
    if (opts.incremental) {
        if (buildIncrementally(opts, cpp, std::move(args), std::move(linkArgs)))
            throw std::runtime_error("native linking failed");
        std::cout << "Built " << pathText(opts.output) << '\n';
        return runOutput(opts);
    }
    write(temp, cpp);
    args.push_back(pathText(temp));
    if (opts.object)
        args.push_back("-c");
    args.insert(args.end(), linkArgs.begin(), linkArgs.end());
    int result = runNative(args);
    if (!result) {
        if (!opts.keep) {
            std::error_code ec;
            fs::remove(temp, ec);
        }
        std::cout << (opts.check ? "Checked " : "Built ")
                  << (opts.check ? pathText(opts.input) : pathText(opts.output)) << "\n";
    } else
        std::cerr << "lessc: native backend failed; intermediate retained at " << pathText(temp) << "\n";
    if (!result && opts.test) {
        int index = 0, failed = 0;
        for (auto &module : loader.modules)
            for (auto d : module.declarations)
                if (d->has("__test")) {
                    int status = run({pathText(opts.output), std::to_string(index++)});
                    std::cout << (status ? "FAIL " : "PASS ") << d->alias << "\n" << std::flush;
                    failed += status != 0;
                }
        std::cout << index - failed << "/" << index << " tests passed\n";
        return failed ? 1 : 0;
    }
    return result ? 1 : runOutput(opts);
}
} // namespace less
int main(int argc, char **argv) {
    try {
#ifdef _WIN32
        (void)argc;
        (void)argv;
        int wideCount = 0;
        auto wideArgs = CommandLineToArgvW(GetCommandLineW(), &wideCount);
        if (!wideArgs)
            throw std::runtime_error("cannot read Windows command line");
        std::vector<std::string> utf8Args;
        for (int i = 0; i < wideCount; ++i)
            utf8Args.push_back(less::pathText(std::filesystem::path(wideArgs[i])));
        LocalFree(wideArgs);
        std::vector<char *> pointers;
        for (auto &arg : utf8Args)
            pointers.push_back(arg.data());
        return less::compile(wideCount, pointers.data());
#else
        return less::compile(argc, argv);
#endif
    } catch (const less::Diagnostic &e) {
        std::cerr << e.location.file << ":" << e.location.line << ":" << e.location.column
                  << ": error: " << e.what() << "\n";
        return 1;
    } catch (const std::exception &e) {
        std::cerr << "lessc: error: " << e.what() << "\n";
        return 1;
    }
}
