#pragma once

#ifdef __linux__
#include <openssl/evp.h>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

namespace sentwin::platform {
class LinuxSha256 {
public:
    LinuxSha256() : context_(EVP_MD_CTX_new(), EVP_MD_CTX_free) {
        if (!context_ || EVP_DigestInit_ex(context_.get(), EVP_sha256(), nullptr) != 1)
            throw std::runtime_error("Cannot initialize SHA-256");
    }
    void update(const void* bytes, size_t size) {
        if (EVP_DigestUpdate(context_.get(), bytes, size) != 1)
            throw std::runtime_error("Cannot update SHA-256");
    }
    std::string finish() {
        std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
        unsigned size = 0;
        if (EVP_DigestFinal_ex(context_.get(), digest.data(), &size) != 1 || size != 32)
            throw std::runtime_error("Cannot finish SHA-256");
        constexpr char hex[] = "0123456789abcdef";
        std::string result;
        result.reserve(64);
        for (unsigned i = 0; i < size; ++i) { result += hex[digest[i] >> 4]; result += hex[digest[i] & 15]; }
        return result;
    }
private:
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context_;
};

inline std::string linux_file_sha256(const std::filesystem::path& path,
    const std::atomic_bool* cancelled = nullptr) {
    if (std::filesystem::file_size(path) > 512ull * 1024 * 1024)
        throw std::runtime_error("Script input exceeds safety limit");
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot read SHA-256 input: " + path.string());
    LinuxSha256 hash;
    std::array<char, 65536> buffer;
    while (stream) {
        if (cancelled && cancelled->load()) throw std::runtime_error("Script detection cancelled");
        stream.read(buffer.data(), buffer.size());
        if (stream.gcount()) hash.update(buffer.data(), static_cast<size_t>(stream.gcount()));
    }
    if (!stream.eof()) throw std::runtime_error("SHA-256 input read failed");
    return hash.finish();
}
} // namespace sentwin::platform
#endif
