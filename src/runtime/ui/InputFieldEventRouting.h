#pragma once
#include "RuntimeUIInputFieldSystem.h"
namespace sentwin::runtime::ui {
inline void append_input_field_events(std::span<const UiInputFieldEvent> source,std::vector<UIPointerEvent>& target) {
    for(const auto& e:source) {
        if(e.type==UiInputFieldEventType::Cancel)continue;
        const auto kind=e.type==UiInputFieldEventType::ValueChanged?UIPointerEventType::TextChanged:
            e.type==UiInputFieldEventType::Submit?UIPointerEventType::TextSubmit:UIPointerEventType::TextEndEdit;
        target.push_back({kind,e.id,{},e.source_frame,e.component_identity});
    }
}
}
