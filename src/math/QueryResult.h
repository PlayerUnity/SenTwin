#pragma once

#include <optional>
#include <utility>

namespace sentwin::math {

enum class QueryStatus {
    Success,
    InvalidArgument,
    UnsupportedProjection,
    UnsupportedDepthConvention,
    InvalidMatrix,
    SingularMatrix,
    InvalidViewport,
    InvalidDepth,
    PointAtInfinity,
    UnrepresentableResult,
    DegenerateRay,
    InvalidPlane,
    Parallel,
    Coplanar,
    BehindRay,
    OutsideImage,
    ViewUnavailable,
    ScopeExpired,
    CameraMissing,
    CameraNotPresented,
};

template<class T>
struct QueryResult {
    QueryStatus status = QueryStatus::InvalidArgument;
    std::optional<T> value;

    bool success() const noexcept { return status == QueryStatus::Success && value.has_value(); }
    explicit operator bool() const noexcept { return success(); }
    static QueryResult ok(T result) { return {QueryStatus::Success, std::move(result)}; }
    static QueryResult failed(QueryStatus status) { return {status, std::nullopt}; }
};

} // namespace sentwin::math
