#pragma once

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sentwin::tests {
inline void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
inline void close(float actual, float expected, const char* message, float tolerance = 2e-5f) {
    if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance * std::max(1.0f, std::abs(expected)))
        throw std::runtime_error(std::string(message) + ": " + std::to_string(actual) + " != " + std::to_string(expected));
}
template<glm::length_t L>
void close(const glm::vec<L, float>& actual, const glm::vec<L, float>& expected,
    const char* message, float tolerance = 2e-5f) {
    for (glm::length_t i = 0; i < L; ++i) close(actual[i], expected[i], message, tolerance);
}
}
