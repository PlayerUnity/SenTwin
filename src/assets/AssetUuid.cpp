#include "AssetUuid.h"

#include <iomanip>
#include <random>
#include <sstream>

std::string generate_asset_uuid() {
    thread_local auto generator = [] {
        std::random_device source;
        std::seed_seq seed{source(), source(), source(), source()};
        return std::mt19937_64(seed);
    }();
    std::uniform_int_distribution<uint64_t> distribution;

    const uint64_t high = distribution(generator);
    const uint64_t low = distribution(generator);

    std::ostringstream stream;
    stream << std::hex << std::setfill('0')
           << std::setw(8) << static_cast<uint32_t>(high >> 32) << "-"
           << std::setw(4) << static_cast<uint16_t>(high >> 16) << "-"
           << std::setw(4) << static_cast<uint16_t>(high) << "-"
           << std::setw(4) << static_cast<uint16_t>(low >> 48) << "-"
           << std::setw(12) << (low & 0x0000FFFFFFFFFFFFull);

    return stream.str();
}
