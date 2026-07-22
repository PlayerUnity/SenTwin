#pragma once

#include <string>

struct AssetHandle {
    std::string uuid;

    bool valid() const { return !uuid.empty(); }

    bool operator==(const AssetHandle&) const = default;
};
