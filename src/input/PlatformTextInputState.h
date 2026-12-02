#pragma once
#include "TextEditingPlatform.h"
#include <utility>

namespace sentwin::input {
// Window-thread owned queue, bounded independently from UI/Scene. Revocation
// discards queued plaintext before native cancellation can reenter the window.
class PlatformTextInputState {
public:
    std::uint64_t session=0;
    bool composing=false, frame_owned=false;
    void begin_frame() { frame_owned=composing; overflow_=false; }
    void activate(std::uint64_t next) {
        session=next; composing=false; frame_owned=false; events_.clear(); bytes_=0; overflow_=false;
    }
    void publish(PlatformTextEventKind kind, std::string text={}, std::size_t cursor=0) {
        if (!session) return;
        if (overflow_) return;
        if (composing || kind!=PlatformTextEventKind::Commit) frame_owned=true;
        if (events_.size()>=256 || text.size()>1024*1024 || bytes_+text.size()>1024*1024) {
            events_.clear(); bytes_=0; composing=false; frame_owned=true;
            overflow_=true;
            events_.push_back({PlatformTextEventKind::Cancel,session,{}}); return;
        }
        if (kind==PlatformTextEventKind::Start || kind==PlatformTextEventKind::Update) composing=true;
        if (kind==PlatformTextEventKind::Cancel) composing=false;
        bytes_+=text.size(); events_.push_back({kind,session,std::move(text),cursor});
    }
    std::vector<PlatformTextEvent> take() { bytes_=0; return std::exchange(events_,{}); }
    bool overflowed() const noexcept { return overflow_; }
    void focus_lost(std::uint64_t old) {
        if (old) events_.push_back({PlatformTextEventKind::FocusLost,old,{}});
        frame_owned=true;
    }
private:
    std::vector<PlatformTextEvent> events_;
    std::size_t bytes_=0;
    bool overflow_=false;
};
}
