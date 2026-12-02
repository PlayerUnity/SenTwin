#pragma once

// Private numerical helpers for the coordinate/geometry query implementation.
#include <glm/glm.hpp>
#include <cmath>
#include <limits>
#include <optional>

namespace sentwin::math::detail {

template<glm::length_t L, class T, glm::qualifier Q>
bool finite(const glm::vec<L, T, Q>& value) {
    for (glm::length_t i = 0; i < L; ++i)
        if (!std::isfinite(value[i])) return false;
    return true;
}

inline bool finite(const glm::dmat4& value) {
    for (glm::length_t i = 0; i < 4; ++i)
        if (!finite(value[i])) return false;
    return true;
}

template<glm::length_t L>
std::optional<glm::vec<L, float>> float_vector(const glm::vec<L, double>& value) {
    for (glm::length_t i = 0; i < L; ++i)
        if (!std::isfinite(value[i]) || std::abs(value[i]) > std::numeric_limits<float>::max()) return {};
    return glm::vec<L, float>(value);
}

inline double length(const glm::dvec3& value) {
    return std::hypot(value.x, value.y, value.z);
}

// Cancellation-aware homogeneous division, not a fixed absolute w threshold.
// A large world coordinate with affine w=1 is not mistaken for infinity.
inline std::optional<glm::dvec3> divide(const glm::dmat4& matrix, const glm::dvec4& input) {
    const auto value = matrix * input;
    double w_scale = 0;
    for (glm::length_t i = 0; i < 4; ++i) w_scale += std::abs(matrix[i][3] * input[i]);
    if (!finite(value) || std::abs(value.w) <= 32 * std::numeric_limits<double>::epsilon() * w_scale)
        return {};
    const auto point = glm::dvec3(value) / value.w;
    return finite(point) ? std::optional{point} : std::nullopt;
}

} // namespace sentwin::math::detail
