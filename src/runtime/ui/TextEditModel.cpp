#include "TextEditModel.h"
#include "UnicodeText.h"

#include <algorithm>
#include <utility>

namespace sentwin::runtime::ui {

TextEditModel::TextEditModel(TextEditOptions options) : options_(options) {}

void TextEditModel::set_read_only(bool value) {
    read_only_ = value;
    if (value) cancel_composition();
}

TextEditResult TextEditModel::prepare(std::string_view input, std::string& output) const {
    if (input.size() > max_utf8_bytes) return {TextEditStatus::CapacityExceeded};
    if (!grapheme_boundaries(input)) return {TextEditStatus::InvalidUtf8};
    if (input.find('\0') != std::string_view::npos) return {TextEditStatus::InvalidText};
    output.reserve(input.size());
    for (std::size_t index = 0; index < input.size();) {
        const auto tail = input.substr(index);
        std::size_t newline_bytes = 0;
        if (tail.front() == '\r') newline_bytes = tail.starts_with("\r\n") ? 2 : 1;
        else if (tail.front() == '\n') newline_bytes = 1;
        else if (tail.starts_with("\xc2\x85")) newline_bytes = 2;
        else if (tail.starts_with("\xe2\x80\xa8") || tail.starts_with("\xe2\x80\xa9")) newline_bytes = 3;
        if (newline_bytes) {
            if (!options_.single_line) output.push_back('\n');
            index += newline_bytes;
        } else output.push_back(input[index++]);
    }
    return {};
}

TextEditResult TextEditModel::replace(std::string_view input, TextSelection range) {
    if (read_only_) return {TextEditStatus::ReadOnly};
    std::string incoming;
    const auto validation = prepare(input, incoming);
    if (validation.status != TextEditStatus::NoChange) return validation;
    const auto first = std::min(range.anchor, range.caret);
    const auto last = std::max(range.anchor, range.caret);
    const auto begin_byte = boundaries_[first], end_byte = boundaries_[last];
    const auto retained_bytes = text_.size() - (end_byte - begin_byte);
    if (incoming.size() > max_utf8_bytes - retained_bytes)
        return {TextEditStatus::CapacityExceeded};
    const auto assemble = [&](std::string_view insertion) {
        return text_.substr(0, begin_byte) + std::string(insertion) + text_.substr(end_byte);
    };
    auto candidate = assemble(incoming);
    auto candidate_boundaries = *grapheme_boundaries(candidate);
    bool truncated = false;
    if (candidate_boundaries.size() - 1 > options_.max_graphemes) {
        // Whole input is first tested in context (combining marks/ZWJ may merge).
        // On overflow use a conservative independent-input grapheme prefix;
        // never delete the unselected suffix to make room.
        const auto retained = length() - (last - first);
        const auto available = retained < options_.max_graphemes ? options_.max_graphemes - retained : 0;
        const auto input_boundaries = *grapheme_boundaries(incoming);
        incoming.resize(input_boundaries[std::min(available, input_boundaries.size() - 1)]);
        candidate = assemble(incoming);
        candidate_boundaries = *grapheme_boundaries(candidate);
        truncated = true;
    }
    if (candidate_boundaries.size() - 1 > options_.max_graphemes)
        return {TextEditStatus::CapacityExceeded}; // Never publish a broken limit invariant.
    const bool changed = candidate != text_;
    // Concatenation can merge clusters. Snap to a real boundary on the right.
    const auto caret = static_cast<std::size_t>(std::lower_bound(
        candidate_boundaries.begin(), candidate_boundaries.end(), begin_byte + incoming.size()) -
        candidate_boundaries.begin());
    text_ = std::move(candidate);
    boundaries_ = std::move(candidate_boundaries);
    selection_ = {caret, caret};
    cancel_composition();
    return {changed ? TextEditStatus::Changed : TextEditStatus::NoChange, truncated};
}

TextEditResult TextEditModel::set_text(std::string_view text) {
    return replace(text, {0, length()});
}
TextEditResult TextEditModel::insert_committed(std::string_view text) { return replace(text, selection_); }
TextEditResult TextEditModel::paste(std::string_view text) { return insert_committed(text); }

std::string TextEditModel::copy() const {
    const auto first = std::min(selection_.anchor, selection_.caret);
    const auto last = std::max(selection_.anchor, selection_.caret);
    return text_.substr(boundaries_[first], boundaries_[last] - boundaries_[first]);
}
TextCutResult TextEditModel::cut() {
    if (read_only_) return {{TextEditStatus::ReadOnly}, {}};
    auto content = copy();
    const auto result = replace({}, selection_);
    return {result, std::move(content)};
}
TextEditResult TextEditModel::backspace() {
    auto range = selection_;
    if (range.anchor == range.caret && range.anchor > 0) --range.anchor;
    return replace({}, range);
}
TextEditResult TextEditModel::delete_forward() {
    auto range = selection_;
    if (range.anchor == range.caret && range.caret < length()) ++range.caret;
    return replace({}, range);
}
void TextEditModel::select(std::size_t anchor, std::size_t caret) {
    cancel_composition();
    selection_ = {std::min(anchor, length()), std::min(caret, length())};
}
void TextEditModel::select_all() { select(0, length()); }
void TextEditModel::move_to(std::size_t caret, bool extend) {
    select(extend ? selection_.anchor : caret, caret);
}
void TextEditModel::move_left(bool extend) {
    const auto target = !extend && selection_.anchor != selection_.caret
        ? std::min(selection_.anchor, selection_.caret)
        : selection_.caret - (selection_.caret > 0 ? 1 : 0);
    move_to(target, extend);
}
void TextEditModel::move_right(bool extend) {
    const auto target = !extend && selection_.anchor != selection_.caret
        ? std::max(selection_.anchor, selection_.caret)
        : std::min(selection_.caret + 1, length());
    move_to(target, extend);
}
void TextEditModel::home(bool extend) { move_to(0, extend); }
void TextEditModel::end(bool extend) { move_to(length(), extend); }

TextEditResult TextEditModel::update_composition(std::string_view text, std::size_t caret) {
    if (read_only_) return {TextEditStatus::ReadOnly};
    std::string normalized;
    const auto validation = prepare(text, normalized);
    if (validation.status != TextEditStatus::NoChange) return validation;
    const auto count = grapheme_boundaries(normalized)->size() - 1;
    TextComposition next{std::move(normalized), std::min(caret, count),
        composition_ ? composition_->replacement : selection_};
    if (composition_ && *composition_ == next) return {};
    composition_ = std::move(next);
    return {TextEditStatus::Changed}; // Preedit changed, not committed value.
}
TextEditResult TextEditModel::commit_composition() {
    if (read_only_) return {TextEditStatus::ReadOnly};
    if (!composition_) return {};
    const auto current = *composition_; // replace clears composition; never alias it.
    return replace(current.text, current.replacement);
}
void TextEditModel::cancel_composition() noexcept { composition_.reset(); }

} // namespace sentwin::runtime::ui
