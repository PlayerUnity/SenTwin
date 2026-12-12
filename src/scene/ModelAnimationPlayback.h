#pragma once

#include "EmbeddedModelMesh.h"
#include <cmath>

namespace sentwin::scene {

// Only these settings are persisted. A selected Clip starts at the given
// offset on Play when autoplay is enabled.
struct ModelAnimationPlayback {
    AssetHandle clip;
    bool autoplay = true;
    bool loop = true;
    double offset_seconds = 0;
    double speed = 1;
    bool operator==(const ModelAnimationPlayback&) const = default;

    bool valid() const {
        return EmbeddedModelMesh::valid_identity(clip.uuid) &&
            std::isfinite(offset_seconds) && offset_seconds >= 0 && offset_seconds <= 86400 &&
            std::isfinite(speed) && speed >= 0.01 && speed <= 16;
    }
};

} // namespace sentwin::scene
