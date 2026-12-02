#pragma once
#include "PlatformTextInputState.h"
struct GLFWwindow;
namespace sentwin::input {
// No Win32 types escape this backend. Same adapter in Editor and Player.
class WindowsTextInput {
public:
    WindowsTextInput(GLFWwindow*, PlatformTextInputState&);
    ~WindowsTextInput();
    bool available() const noexcept { return installed_; }
    void activate(std::uint64_t);
    void cancel();
    void caret(TextInputRect);
    // Called only from the installed window subclass, on its owner thread.
    std::intptr_t message(unsigned, std::uintptr_t, std::intptr_t, bool& handled);
private:
    void* window_=nullptr;
    PlatformTextInputState& state_;
    bool installed_=false;
};
}
