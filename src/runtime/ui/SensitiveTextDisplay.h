#pragma once
#include <string>
#include <string_view>
#include <utility>

namespace sentwin::runtime::ui {
// Explicit render-only exposure, not a text event/debug label/serialized value.
// Standard strings are NOT reliably erased by destruction. No stream/format or
// implicit string conversion is provided; consumers must opt into rendering.
class SensitiveTextDisplay final {
public:
    explicit SensitiveTextDisplay(std::string text):text_(std::move(text)) {}
    SensitiveTextDisplay(const SensitiveTextDisplay&)=delete;
    SensitiveTextDisplay& operator=(const SensitiveTextDisplay&)=delete;
    std::string_view render_utf8() const noexcept { return text_; }
private:
    std::string text_;
};
}
