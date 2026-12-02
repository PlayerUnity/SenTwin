#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <algorithm>
#include <cstdint>

namespace sentwin::input {
struct ImeUtf8 { std::string utf8; std::size_t cursor=0; };
// IMM cursor uses UTF-16 units. Invalid input is rejected atomically; a cursor
// inside a surrogate pair is snapped backward, never into an encoded scalar.
inline std::optional<ImeUtf8> decode_ime_utf16(std::u16string_view text, std::size_t cursor) {
    if (text.size()>512*1024) return {};
    ImeUtf8 out;
    cursor=std::min(cursor,text.size());
    for (std::size_t i=0;i<text.size();) {
        std::uint32_t cp=text[i++];
        if (!cp) return {};
        if (cp>=0xd800 && cp<=0xdbff) {
            if (i==text.size() || text[i]<0xdc00 || text[i]>0xdfff) return {};
            cp=0x10000+((cp-0xd800)<<10)+(text[i++]-0xdc00);
        } else if (cp>=0xdc00 && cp<=0xdfff) return {};
        if (i<=cursor) ++out.cursor;
        if (cp<0x80) out.utf8.push_back(static_cast<char>(cp));
        else if (cp<0x800) { out.utf8.push_back(static_cast<char>(0xc0|(cp>>6))); out.utf8.push_back(static_cast<char>(0x80|(cp&63))); }
        else if (cp<0x10000) { out.utf8.push_back(static_cast<char>(0xe0|(cp>>12))); out.utf8.push_back(static_cast<char>(0x80|((cp>>6)&63))); out.utf8.push_back(static_cast<char>(0x80|(cp&63))); }
        else { out.utf8.push_back(static_cast<char>(0xf0|(cp>>18))); out.utf8.push_back(static_cast<char>(0x80|((cp>>12)&63))); out.utf8.push_back(static_cast<char>(0x80|((cp>>6)&63))); out.utf8.push_back(static_cast<char>(0x80|(cp&63))); }
        if (out.utf8.size()>1024*1024) return {};
    }
    return out;
}
}
