#include <array>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

std::uint32_t mix(std::uint32_t value) {
    value ^= value >> 16;
    value *= 0x7FEB352Du;
    return value ^ (value >> 15);
}

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const std::string_view mode(argv[1]);
    if (mode != "scalar" && mode != "grid" && mode != "text")
        return 2;
    std::array<std::uint32_t, 4096> cells{};
    for (std::size_t i = 0; i < cells.size(); ++i)
        cells.at(i) = mix(static_cast<std::uint32_t>(i));

    std::string bytes;
    if (mode == "text")
        for (std::uint32_t i = 0; i < 4096; ++i)
            bytes.push_back(static_cast<char>(mix(i) & 255));

    std::uint32_t checksum = 1;
    using Clock = std::chrono::steady_clock;
    const auto started = Clock::now();
    if (mode == "grid") {
        for (int pass = 0; pass < 8192; ++pass)
            for (std::size_t i = 0; i < cells.size(); ++i) {
                const auto neighbor = (i + 31) & 4095;
                cells.at(i) = mix(cells.at(i) + cells.at(neighbor));
                checksum += cells.at(i);
            }
    } else if (mode == "text") {
        for (int pass = 0; pass < 8192; ++pass)
            for (std::size_t i = 0; i < bytes.size(); ++i)
                checksum = mix(checksum + static_cast<unsigned char>(bytes.at(i)));
    } else {
        for (std::uint32_t i = 0; i < 33554432; ++i)
            checksum = mix(checksum + i);
    }
    const auto elapsed = std::chrono::duration<double>(Clock::now() - started).count();
    std::cout << checksum << '\n' << std::setprecision(15) << elapsed << '\n';
}
