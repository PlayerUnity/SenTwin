#include "RuntimeUIInputFieldSystem.h"
#include "UIWorldPointer.h"
#include "UnicodeText.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>
#include <atomic>

namespace sentwin::runtime::ui {
namespace {
std::uint64_t next_text_session() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1,std::memory_order_relaxed);
}
std::size_t scalar_count(std::string_view text) {
    return std::ranges::count_if(text,[](unsigned char c){return (c&0xc0)!=0x80;});
}
std::size_t composition_grapheme(std::string_view text, std::size_t scalar) {
    const auto boundaries=grapheme_boundaries(text);
    if (!boundaries) return 0;
    std::size_t result=0, count=0;
    for (std::size_t i=1;i<boundaries->size();++i)
        if ((count+=scalar_count(text.substr((*boundaries)[i-1],(*boundaries)[i]-(*boundaries)[i-1])))<=scalar) result=i;
    return result;
}
std::vector<std::size_t> scalar_stops(const TextEditModel& model, bool password) {
    const auto bytes = *grapheme_boundaries(model.text());
    std::vector<std::size_t> result{0};
    std::size_t scalar = 0, byte = 0;
    for (std::size_t i = 1; i < bytes.size(); ++i) {
        if (password) scalar = i;
        else for (; byte < bytes[i]; ++byte)
            if ((static_cast<unsigned char>(model.text()[byte]) & 0xc0) != 0x80) ++scalar;
        result.push_back(scalar);
    }
    return result;
}
}

void RuntimeUIInputFieldSystem::blur() noexcept {
    if (const auto found = entries_.find(focused_); found != entries_.end()) {
        if (found->second.revealed) ++found->second.text_revision;
        found->second.revealed=false;
        found->second.reveal_display.reset();
        found->second.focus_baseline.clear();
        found->second.pending_pointer.reset();
        found->second.press_shape.reset();
        if (found->second.model.composition()) ++found->second.text_revision;
        found->second.model.cancel_composition();
    }
    focused_ = {};
    platform_session_ = 0;
    owns_left_ = false;
    dragging_ = false;
    repeat_key_ = sentwin::input::SenTwinKey::Unknown;
}
void RuntimeUIInputFieldSystem::reset() {
    blur();
    entries_.clear();
    has_scope_ = false;
    last_frame_ = 0;
    last_time_ = 0;
    pending_events_.clear(); pending_focus_.reset();
}
std::optional<std::string> RuntimeUIInputFieldSystem::read_text(const GameObjectId& id,std::uint64_t instance) const {
    const auto entry=entries_.find(id);
    if(entry==entries_.end() || entry->second.component_identity!=instance) return {};
    return entry->second.model.text();
}
void RuntimeUIInputFieldSystem::ensure_field(const GameObjectId& id,std::uint64_t instance,const UiInputFieldData& config) {
    const auto found=entries_.find(id);
    if(found!=entries_.end()&&found->second.component_identity==instance)return;
    if(focused_==id)blur();
    TextEditModel model({true,config.max_graphemes});model.set_text(config.password?"":config.initial_text);
    model.set_read_only(config.read_only);
    entries_.insert_or_assign(id,Entry{instance,config,std::move(model)});
}
bool RuntimeUIInputFieldSystem::set_runtime_text(const GameObjectId& id,std::uint64_t instance,std::string_view text,bool notify) {
    const auto it=entries_.find(id);if(it==entries_.end() || it->second.component_identity!=instance)return false;
    auto& entry=it->second;
    const bool readonly=entry.model.read_only();entry.model.set_read_only(false);
    const auto changed=entry.model.set_text(text);entry.model.set_read_only(readonly);
    if(changed.status!=TextEditStatus::Changed && changed.status!=TextEditStatus::NoChange)return false;
    if(changed.changed()) {
        ++entry.text_revision;entry.reveal_display.reset();
        if(notify)pending_events_.push_back({UiInputFieldEventType::ValueChanged,id,instance,0});
    }
    return true;
}

UiInputFieldFrameResult RuntimeUIInputFieldSystem::evaluate(const UIPointerScope& scope,
    std::span<const UiInputFieldCandidate> fields, std::span<const UIDrawCommand> commands,
    UiVec2 viewport, const sentwin::input::RoutedInputFrame& frame,
    std::span<const UiTextEditGeometry> geometry, sentwin::input::ITextEditingPlatform* platform,
    double monotonic_seconds, const UiPointerProjectionFrame* projection) {
    using namespace sentwin::input;
    UiInputFieldFrameResult result;
    const auto text_events=platform ? platform->take_text_events() : std::vector<PlatformTextEvent>{};
    const bool ime_owned=platform && platform->ime_owns_edit_keys();
    const bool lifetime_changed = !has_scope_ || scope_.project_uuid != scope.project_uuid ||
        scope_.scene_identity != scope.scene_identity || scope_.scene_generation != scope.scene_generation ||
        scope_.play_session_generation != scope.play_session_generation || scope_.runtime_epoch != scope.runtime_epoch;
    if (lifetime_changed) {
        if(has_scope_)reset();
        scope_ = scope; has_scope_ = true;
    } else if (scope_.input_generation != scope.input_generation) { blur(); scope_ = scope; }
    const bool active = (!projection || projection->scope==scope) && frame.runtime_allowed && frame.ui_pointer_allowed &&
        !scope.project_uuid.empty() && !scope.scene_identity.empty() && scope.scene_generation != 0 &&
        scope.play_session_generation != 0 && frame.runtime.window_focused() && valid_viewport(viewport) &&
        scope.input_generation == frame.input_generation && scope.play_session_generation == frame.play_session_generation;
    if (!active) blur();
    std::erase_if(entries_, [&](const auto& pair) {
        return std::ranges::none_of(fields, [&](const auto& f) { return f.id == pair.first; });
    });
    for (const auto& field : fields) {
        auto found = entries_.find(field.id);
        if (found == entries_.end() || found->second.component_identity != field.component_identity) {
            if (focused_ == field.id) blur();
            TextEditModel model({true, field.data.max_graphemes});
            model.set_text(field.data.password ? "" : field.data.initial_text);
            model.set_read_only(field.data.read_only);
            entries_.insert_or_assign(field.id, Entry{field.component_identity, field.data, std::move(model)});
        } else if (found->second.config != field.data) {
            auto& entry = found->second;
            const auto& before = entry.config;
            if (before.max_graphemes != field.data.max_graphemes || before.password != field.data.password ||
                before.initial_text != field.data.initial_text) {
                TextEditModel next({true, field.data.max_graphemes});
                next.set_text(before.initial_text != field.data.initial_text || before.password != field.data.password
                    ? (field.data.password ? "" : field.data.initial_text) : entry.model.text());
                entry.model = std::move(next);
                entry.scroll_x = 0;
                entry.focus_baseline = field.data.password ? "" : entry.model.text();
            }
            entry.model.set_read_only(field.data.read_only);
            entry.revealed=false; entry.reveal_display.reset();
            entry.config = field.data;
            entry.pending_pointer.reset();
            entry.press_shape.reset();
            ++entry.text_revision;
        }
    }
    const auto can_focus = [&](const GameObjectId& id) {
        const auto found = entries_.find(id);
        return (!projection || projection->available(id)) && found != entries_.end() && found->second.config.enabled && found->second.config.interactable &&
            std::ranges::any_of(commands, [&](const auto& c) {
                return c.game_object_id == id && c.active && c.raycast_target &&
                    (!projection || projection->project_rect(id,c.screen_rect,c.transform).has_value()) &&
                    c.screen_rect.size.x > 0 && c.screen_rect.size.y > 0 &&
                    c.clip_rect.size.x > 0 && c.clip_rect.size.y > 0;
            });
    };
    if (!can_focus(focused_)) blur();
    for (auto& [id,entry]:entries_) if (entry.config.password && (!active || !can_focus(id)) &&
        (entry.model.length() || entry.model.composition() || entry.revealed)) {
        TextEditModel empty({true,entry.config.max_graphemes});
        empty.set_read_only(entry.config.read_only);
        entry.model=std::move(empty);
        entry.revealed=false; entry.reveal_display.reset(); entry.focus_baseline.clear();
        ++entry.text_revision;
    }
    const bool previously_focused = focused_.valid();
    const bool new_frame = frame.source_frame_sequence && frame.source_frame_sequence != last_frame_;
    const double now = std::isfinite(monotonic_seconds) ? monotonic_seconds : last_time_;
    const double elapsed = std::clamp(now - last_time_, 0.0, 0.25);
    if (now < last_time_) repeat_key_ = SenTwinKey::Unknown;
    const auto emit = [&](UiInputFieldEventType type, const GameObjectId& id) {
        if(type==UiInputFieldEventType::ValueChanged && std::ranges::any_of(result.events,[&](const auto& e){return e.id==id&&e.type==type;}))return;
        if (const auto found = entries_.find(id); found != entries_.end())
            result.events.push_back({type, id, found->second.component_identity, frame.source_frame_sequence});
    };
    const auto focus = [&](GameObjectId id) {
        if (focused_ == id) return;
        if (focused_.valid()) emit(UiInputFieldEventType::EndEdit, focused_);
        blur();
        focused_ = std::move(id);
        if (focused_.valid()) {
            platform_session_=next_text_session();
            auto& entry = entries_.at(focused_);
            entry.focus_baseline = entry.config.password ? "" : entry.model.text();
        }
    };
    const auto measured = [&](const GameObjectId& id, const Entry& entry) -> const UiTextEditGeometry* {
        for (const auto& g : geometry) {
            if (g.id != id || g.component_identity != entry.component_identity ||
                g.text_revision != entry.text_revision || g.caret_stops.empty()) continue;
            if (std::ranges::any_of(commands, [&](const auto& c) {
                return c.game_object_id == id && (!g.canvas_id.valid() || c.canvas_id==g.canvas_id) && c.screen_rect.min == g.source_rect.min &&
                    c.screen_rect.size == g.source_rect.size && c.clip_rect.min == g.source_clip.min &&
                    c.clip_rect.size == g.source_clip.size && c.transform == g.transform;
            })) return &g;
        }
        return nullptr;
    };
    const auto position = [&](Entry& entry, const UiTextEditGeometry& g, UiVec2 pixel, bool extend) {
        const auto local = g.transform.inverse(pixel);
        const auto stops = scalar_stops(entry.model, entry.config.password && !entry.revealed);
        float nearest = std::numeric_limits<float>::max();
        std::size_t chosen = 0;
        const float x = local.x - g.content_rect.min.x + entry.scroll_x;
        for (std::size_t i = 0; i < stops.size(); ++i) {
            const float distance = std::abs(g.caret_stops[std::min(stops[i], g.caret_stops.size()-1)] - x);
            if (distance < nearest) { nearest = distance; chosen = i; }
        }
        entry.model.select(extend ? entry.model.selection().anchor : chosen, chosen);
    };
    // Borrow the last actually laid-out insertion geometry for this evaluation.
    // A composition/text event can advance text_revision below before the next
    // render publishes metrics. Reproject this local geometry, never reuse a
    // fixed host-screen IME position while the camera/Canvas is moving.
    const UiTextEditGeometry* insertion_geometry=nullptr;
    GameObjectId insertion_owner;
    if(focused_.valid()) {
        insertion_owner=focused_;
        insertion_geometry=measured(focused_,entries_.at(focused_));
        if(projection&&insertion_geometry&&!entries_.at(focused_).pending_pointer&&
            !projection->project_rect(focused_,insertion_geometry->caret_rect,insertion_geometry->transform)) {
            // Same invalidation policy as a hidden/disabled field: cancel IME
            // and release focus without a business Submit or restoring a value.
            blur();insertion_geometry=nullptr;
        }
    }
    if (active && new_frame) {
        for(const auto& e:pending_events_) {
            const auto it=entries_.find(e.id);
            if(it!=entries_.end()&&it->second.component_identity==e.component_identity&&can_focus(e.id))emit(e.type,e.id);
        }
        pending_events_.clear();
        if(pending_focus_) {
            const auto [id,instance]=*pending_focus_;
            const auto it=entries_.find(id);
            if(it!=entries_.end()&&it->second.component_identity==instance&&can_focus(id))focus(id);
            pending_focus_.reset();
        }
        last_frame_ = frame.source_frame_sequence;
        last_time_ = now;
        const auto pressed = [&](SenTwinKey key) { return frame.runtime.key_phase(key) == InputButtonPhase::Pressed; };
        const bool shift = frame.runtime.key_down(SenTwinKey::LeftShift) || frame.runtime.key_down(SenTwinKey::RightShift);
        const bool alt = frame.runtime.key_down(SenTwinKey::LeftAlt) || frame.runtime.key_down(SenTwinKey::RightAlt);
        const bool super = frame.runtime.key_down(SenTwinKey::LeftSuper) || frame.runtime.key_down(SenTwinKey::RightSuper);
        const bool control = frame.runtime.key_down(SenTwinKey::LeftControl) || frame.runtime.key_down(SenTwinKey::RightControl);
        const auto modifier = platform ? platform->shortcut_modifier() : TextShortcutModifier::Control;
        const bool primary = (modifier == TextShortcutModifier::Super ? super : control) && !alt;
        const auto pointer = frame.runtime.mouse_game_view_position();
        if (frame.runtime.mouse_button_phase(SenTwinMouseButton::Left) == InputButtonPhase::Pressed) {
            const auto hit = projection ? projection->resolved.hit.object : UIHitTester::hit_test(commands, {pointer.x, pointer.y}, viewport);
            const bool same = hit == focused_;
            focus(can_focus(hit) ? hit : GameObjectId{});
            owns_left_ = focused_.valid();
            dragging_ = owns_left_;
            if (focused_.valid()) {
                auto& entry = entries_.at(focused_);
                auto shape = std::ranges::find_if(commands,[&](const auto& c){return c.game_object_id==focused_&&c.input_field_surface;});
                if(shape==commands.end())shape=std::ranges::find_if(commands,[&](const auto& c){return c.game_object_id==focused_;});
                const auto mapped = projection ? projection->point_for(focused_) : std::optional(UiVec2{pointer.x,pointer.y});
                bool toggle=false;
                if (entry.config.password && shape!=commands.end()) {
                    const auto local=shape->transform.inverse(mapped.value_or(UiVec2{-1e20f,-1e20f}));
                    const auto rect=password_toggle_rect(shape->screen_rect);
                    toggle=local.x>=rect.min.x && local.x<rect.min.x+rect.size.x &&
                        local.y>=rect.min.y && local.y<rect.min.y+rect.size.y;
                }
                if (toggle) {
                    entry.revealed=!entry.revealed; entry.reveal_display.reset(); ++entry.text_revision;
                    entry.pending_pointer.reset(); entry.press_shape.reset(); dragging_=false;
                } else {
                if (entry.model.composition()) {
                    entry.model.cancel_composition(); ++entry.text_revision;
                    if (platform) platform->cancel_composition();
                    platform_session_=next_text_session();
                }
                entry.pending_pointer = mapped;
                entry.pending_extend = shift && same;
                if (shape!=commands.end()) entry.press_shape=*shape;
                }
            }
        }
        if (focused_.valid()) {
            if(insertion_owner!=focused_) {
                insertion_owner=focused_;
                insertion_geometry=measured(focused_,entries_.at(focused_));
            }
            auto& entry=entries_.at(focused_);
            for (const auto& event:text_events) {
                if (event.session!=platform_session_) continue;
                if (event.kind==PlatformTextEventKind::FocusLost) {
                    if (entry.config.password) {
                        entry.model=TextEditModel({true,entry.config.max_graphemes});
                        entry.model.set_read_only(entry.config.read_only); ++entry.text_revision;
                    }
                    blur(); break;
                }
                if (event.kind==PlatformTextEventKind::Start) entry.model.update_composition("",0);
                else if (event.kind==PlatformTextEventKind::Update)
                    entry.model.update_composition(event.text,composition_grapheme(event.text,event.cursor_scalars));
                else if (event.kind==PlatformTextEventKind::Commit) {
                    if (entry.model.composition()) {
                        const auto accepted=entry.model.update_composition(event.text,composition_grapheme(event.text,scalar_count(event.text)));
                        if (accepted.status==TextEditStatus::Changed || accepted.status==TextEditStatus::NoChange)
                            { if(entry.model.commit_composition().changed())emit(UiInputFieldEventType::ValueChanged,focused_); }
                        else entry.model.cancel_composition();
                    } else if(entry.model.insert_committed(event.text).changed())emit(UiInputFieldEventType::ValueChanged,focused_);
                } else entry.model.cancel_composition();
                ++entry.text_revision;
                entry.pending_pointer.reset(); entry.press_shape.reset(); dragging_=false;
            }
        }
        if (pressed(SenTwinKey::Tab) && !alt && !primary && !ime_owned) {
            // Saved Canvas order / hierarchy paint order, then stable ID. Never map iteration order.
            std::vector<const UIDrawCommand*> order;
            for (const auto& command : commands) if (can_focus(command.game_object_id)) order.push_back(&command);
            std::ranges::sort(order, [](const auto* a, const auto* b) {
                return std::tie(a->canvas_sort_order,a->paint_order,a->control_order,a->game_object_id) <
                    std::tie(b->canvas_sort_order,b->paint_order,b->control_order,b->game_object_id);
            });
            std::vector<GameObjectId> ids;
            for (const auto* command : order)
                if (std::ranges::find(ids,command->game_object_id)==ids.end()) ids.push_back(command->game_object_id);
            if (!ids.empty()) {
                const auto found = std::ranges::find(ids,focused_);
                const auto index = found == ids.end() ? (shift ? ids.size()-1 : 0) :
                    (static_cast<std::size_t>(found-ids.begin()) + ids.size() + (shift ? -1 : 1)) % ids.size();
                const auto target = ids[index];
                if (target == focused_) { emit(UiInputFieldEventType::EndEdit,focused_); blur(); }
                focus(target);
                entries_.at(focused_).model.end();
                owns_left_ = false;
                result.consume_keyboard = true;
            }
        }
        if (focused_.valid()) {
            auto& entry = entries_.at(focused_);
            auto& model = entry.model;
            if (const auto* g = measured(focused_,entry)) {
                entry.scroll_x = g->scroll_x;
                if (entry.press_shape && (entry.press_shape->screen_rect.min!=g->source_rect.min ||
                    entry.press_shape->screen_rect.size!=g->source_rect.size || entry.press_shape->transform!=g->transform ||
                    entry.press_shape->clip_rect.min!=g->source_clip.min || entry.press_shape->clip_rect.size!=g->source_clip.size)) {
                    entry.pending_pointer.reset(); entry.press_shape.reset();
                    dragging_=false; owns_left_=false;
                }
                if (entry.pending_pointer) {
                    position(entry,*g,*entry.pending_pointer,entry.pending_extend);
                    entry.pending_pointer.reset();
                } else if (dragging_ && frame.runtime.mouse_button_down(SenTwinMouseButton::Left)) {
                    const auto mapped=projection ? projection->point_for(focused_) : std::optional(UiVec2{pointer.x,pointer.y});
                    if(!mapped){dragging_=false;owns_left_=false;}
                    const auto local = g->transform.inverse(mapped.value_or(UiVec2{g->content_rect.min.x,g->content_rect.min.y}));
                    const float edge = local.x < g->content_rect.min.x ? local.x-g->content_rect.min.x :
                        std::max(0.0f,local.x-g->content_rect.min.x-g->content_rect.size.x);
                    entry.scroll_x = std::clamp(entry.scroll_x + edge*static_cast<float>(elapsed)*8.0f,0.0f,
                        std::max(0.0f,g->caret_stops.back()-g->content_rect.size.x+2));
                    if(mapped)position(entry,*g,*mapped,true);
                }
            }
            const auto edit = [&](TextEditResult changed) {
                if (changed.changed()) {
                    emit(UiInputFieldEventType::ValueChanged,focused_);
                    ++entry.text_revision;
                    entry.pending_pointer.reset();
                    entry.press_shape.reset();
                    dragging_ = false;
                }
            };
            if (ime_owned || model.composition()) {
                repeat_key_=SenTwinKey::Unknown; // IME owns confirmation/navigation, including its closing frame.
            } else if (pressed(SenTwinKey::Escape)) {
                if (model.composition()) model.cancel_composition();
                else {
                    if (!model.read_only()) edit(model.set_text(entry.config.password ? "" : entry.focus_baseline));
                    emit(UiInputFieldEventType::Cancel,focused_);
                    focus({});
                }
            } else if (primary) {
                repeat_key_ = SenTwinKey::Unknown;
                if (pressed(SenTwinKey::A)) {
                    model.select_all(); entry.pending_pointer.reset(); entry.press_shape.reset(); dragging_=false;
                }
                if (platform && !entry.config.password && pressed(SenTwinKey::C)) {
                    const auto text = model.copy();
                    if (!text.empty() && !platform->write_clipboard_utf8(text)) result.clipboard_failed = true;
                }
                if (platform && !entry.config.password && !model.read_only() && pressed(SenTwinKey::X)) {
                    const auto text = model.copy();
                    if (!text.empty()) {
                        if (platform->write_clipboard_utf8(text)) edit(model.cut().edit);
                        else result.clipboard_failed = true;
                    }
                }
                if (platform && !model.read_only() && (!entry.config.password || entry.config.allow_password_paste) && pressed(SenTwinKey::V)) {
                    if (const auto text = platform->read_clipboard_utf8()) edit(model.paste(*text));
                    else result.clipboard_failed = true;
                }
                // Z/Y intentionally consumed: no internal Undo yet, never authoring Scene Undo.
            } else if (!super && (!control || alt)) {
                const auto run_key = [&](SenTwinKey key) {
                    if (key == SenTwinKey::Left) model.move_left(shift);
                    else if (key == SenTwinKey::Right) model.move_right(shift);
                    else if (key == SenTwinKey::Backspace) edit(model.backspace());
                    else if (key == SenTwinKey::Delete) edit(model.delete_forward());
                    entry.pending_pointer.reset();
                    entry.press_shape.reset(); dragging_=false;
                };
                for (auto key : {SenTwinKey::Left,SenTwinKey::Right,SenTwinKey::Backspace,SenTwinKey::Delete}) {
                    if (pressed(key)) { run_key(key); repeat_key_=key; repeat_at_=now+0.45; }
                }
                if (repeat_key_ != SenTwinKey::Unknown) {
                    if (!frame.runtime.key_down(repeat_key_)) repeat_key_=SenTwinKey::Unknown;
                    else if (now+1e-9 >= repeat_at_) {
                        const auto count = static_cast<unsigned>(std::min(64.0,std::floor((now-repeat_at_+1e-9)/0.04)+1));
                        const auto key = repeat_key_;
                        for (unsigned i=0;i<count;++i) run_key(key);
                        repeat_at_ += count*0.04;
                        if (repeat_at_ <= now) repeat_at_=now+0.04; // Bounded catch-up after a long suspension.
                    }
                }
                if (pressed(SenTwinKey::Home)) { model.home(shift); entry.pending_pointer.reset(); entry.press_shape.reset(); dragging_=false; }
                if (pressed(SenTwinKey::End)) { model.end(shift); entry.pending_pointer.reset(); entry.press_shape.reset(); dragging_=false; }
                if (!frame.runtime.text_input().empty()) edit(model.insert_committed(frame.runtime.text_input()));
                if (pressed(SenTwinKey::Enter) && frame.runtime.text_input().empty()) {
                    emit(UiInputFieldEventType::Submit,focused_);
                    focus({});
                }
            }
        }
    }
    result.consume_keyboard |= active && (previously_focused || focused_.valid() || ime_owned);
    if (platform) {
        bool writable=focused_.valid() && !entries_.at(focused_).model.read_only();
        std::optional<UiCalculatedRect> caret;
        if (writable) {
            auto& entry=entries_.at(focused_);
            const auto* g=measured(focused_,entry);
            if(!g&&insertion_owner==focused_)g=insertion_geometry;
            if (g) {
                caret=projection ? projection->project_rect(focused_,g->caret_rect,g->transform) :
                    std::optional(ui_polygon_bounds(ui_corners(g->caret_rect,g->transform)));
                if(projection&&!caret) {
                    if(entry.model.composition()){entry.model.cancel_composition();++entry.text_revision;platform->cancel_composition();}
                    writable=false;
                }
            } else if(projection) writable=false; // No trusted metrics: no stale native caret/session.
        }
        platform->set_text_input_session(writable ? platform_session_ : 0);
        if(writable&&caret)platform->set_text_input_caret({caret->min.x,caret->min.y,caret->size.x,caret->size.y});
    }
    result.consume_left = active && owns_left_;
    if (!frame.runtime.mouse_button_down(SenTwinMouseButton::Left)) { owns_left_=false; dragging_=false; }
    for (const auto& field : fields) {
        auto& entry = entries_.at(field.id);
        if (!entry.config.enabled) continue;
        const auto& model = entry.model;
        UiInputFieldPresentation value;
        value.id=field.id;
        value.focused=focused_==field.id;
        value.placeholder=model.text().empty();
        value.text_revision=entry.text_revision;
        value.scroll_x=entry.scroll_x;
        value.display_text=value.placeholder ? entry.config.placeholder :
            entry.config.password ? std::string(model.length(),'*') : model.text();
        const bool mask=entry.config.password && !entry.revealed;
        const auto stops = scalar_stops(model,mask);
        value.caret_codepoints=stops[model.selection().caret];
        value.anchor_codepoints=stops[model.selection().anchor];
        if (const auto& comp=model.composition()) {
            value.committed_display_text=model.text().empty() ? "" :
                entry.config.password ? std::string(model.length(),'*') : model.text();
            const auto bytes=*grapheme_boundaries(model.text());
            const auto cb=*grapheme_boundaries(comp->text);
            const auto first=std::min(comp->replacement.anchor,comp->replacement.caret);
            const auto last=std::max(comp->replacement.anchor,comp->replacement.caret);
            const auto prefix=entry.config.password ? std::string(first,'*') : model.text().substr(0,bytes[first]);
            const auto preedit=entry.config.password ? std::string(cb.size()-1,'*') : comp->text;
            const auto suffix=entry.config.password ? std::string(model.length()-last,'*') : model.text().substr(bytes[last]);
            value.display_text=prefix+preedit+suffix;
            value.placeholder=false; value.composing=true;
            value.composition_begin=stops[first];
            value.composition_end=value.composition_begin+(mask ? cb.size()-1 : scalar_count(comp->text));
            value.caret_codepoints=value.composition_begin+(mask ? comp->caret : scalar_count(std::string_view(comp->text).substr(0,cb[comp->caret])));
            value.anchor_codepoints=value.caret_codepoints;
        }
        value.password_revealed=entry.config.password && entry.revealed;
        if (value.password_revealed) {
            if (!entry.reveal_display || entry.reveal_revision!=entry.text_revision) {
                std::string render_text=model.text();
                if (const auto& comp=model.composition()) {
                    const auto bytes=*grapheme_boundaries(model.text());
                    const auto first=std::min(comp->replacement.anchor,comp->replacement.caret);
                    const auto last=std::max(comp->replacement.anchor,comp->replacement.caret);
                    render_text.replace(bytes[first],bytes[last]-bytes[first],comp->text);
                }
                entry.reveal_display=std::make_shared<const SensitiveTextDisplay>(std::move(render_text));
                entry.reveal_revision=entry.text_revision;
            }
            if (!value.placeholder) value.visible_password=entry.reveal_display;
        }
        result.presentation.push_back(std::move(value));
    }
    return result;
}
} // namespace sentwin::runtime::ui
