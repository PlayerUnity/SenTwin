#pragma once

#include <filesystem>
#include <string>

namespace sentwin::core {

inline std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string value = path.generic_u8string();
    return {
        reinterpret_cast<const char*>(value.data()),
        value.size(),
    };
}

inline std::filesystem::path path_from_utf8(
    const std::string& value) {
    std::u8string utf8;
    utf8.resize(value.size());
    for (size_t index = 0; index < value.size(); ++index)
        utf8[index] = static_cast<char8_t>(
            static_cast<unsigned char>(value[index]));
    return std::filesystem::path(utf8);
}

} // namespace sentwin::core
