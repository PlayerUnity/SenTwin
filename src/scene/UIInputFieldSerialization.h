#pragma once
#include "UIInputFieldComponent.h"
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace sentwin::scene {
inline nlohmann::json input_field_to_json(const sentwin::runtime::ui::UiInputFieldData& data) {
    const auto color = [](const auto& c) { return nlohmann::json::array({c.r,c.g,c.b,c.a}); };
    return {{"type", "UIInputField"}, {"data_version", UIInputFieldComponent::kDataVersion},
        {"enabled",data.enabled}, {"interactable",data.interactable}, {"read_only",data.read_only},
        {"password",data.password}, {"initial_text",data.password ? "" : data.initial_text},
        {"allow_password_paste",data.allow_password_paste},
        {"placeholder",data.placeholder}, {"max_graphemes",data.max_graphemes},
        {"font_size",data.font_size}, {"padding",data.padding},
        {"text_color",color(data.text_color)}, {"background_color",color(data.background_color)}};
}
inline sentwin::runtime::ui::UiInputFieldData input_field_from_json(const nlohmann::json& source) {
    using namespace sentwin::runtime::ui;
    const auto version=source.value("data_version", 0u);
    if (version!=1 && version!=UIInputFieldComponent::kDataVersion)
        throw std::runtime_error("Unsupported UIInputField data version");
    UiInputFieldData data;
    data.enabled=source.value("enabled",true); data.interactable=source.value("interactable",true);
    data.read_only=source.value("read_only",false); data.password=source.value("password",false);
    data.allow_password_paste=version>=2 ? source.value("allow_password_paste",true) : true;
    data.initial_text=source.value("initial_text",std::string{});
    data.placeholder=source.value("placeholder",std::string{"Enter text..."});
    const auto limit=source.value("max_graphemes",std::int64_t{256});
    if(limit<0 || limit>65536) throw std::runtime_error("Invalid InputField length");
    data.max_graphemes=static_cast<std::uint32_t>(limit);
    data.font_size=source.value("font_size",24.0f); data.padding=source.value("padding",6.0f);
    const auto color=[&](const char* key, UiColor fallback){
        if(!source.contains(key))return fallback;
        const auto& v=source.at(key);
        if(!v.is_array()||v.size()!=4)throw std::runtime_error("Invalid InputField color");
        return UiColor{v[0].get<float>(),v[1].get<float>(),v[2].get<float>(),v[3].get<float>()};
    };
    data.text_color=color("text_color",data.text_color);
    data.background_color=color("background_color",data.background_color);
    UIInputFieldComponent probe;
    if(!probe.set_data(data))throw std::runtime_error("Invalid InputField configuration");
    return data;
}
} // namespace sentwin::scene
