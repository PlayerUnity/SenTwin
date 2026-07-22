#pragma once

#include "../AssetHandle.h"

#include <memory>

template <typename AssetT>
struct AssetRef {
    AssetHandle handle;
    std::shared_ptr<AssetT> asset;

    bool valid() const {
        return handle.valid();
    }

    bool resolved() const {
        return valid() && asset != nullptr;
    }

    void reset_runtime_asset() {
        asset.reset();
    }

    void clear() {
        handle = AssetHandle{};
        asset.reset();
    }
};
