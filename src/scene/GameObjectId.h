#pragma once

#include <compare>
#include <functional>
#include <string>
#include <string_view>

class GameObjectId {
public:
    GameObjectId() = default;
    explicit GameObjectId(std::string value);

    static GameObjectId generate();
    static GameObjectId from_string(std::string_view value);

    bool valid() const { return !value_.empty(); }
    const std::string& value() const { return value_; }

    auto operator<=>(const GameObjectId&) const = default;

private:
    std::string value_;
};

template <>
struct std::hash<GameObjectId> {
    size_t operator()(const GameObjectId& id) const noexcept {
        return std::hash<std::string>{}(id.value());
    }
};
