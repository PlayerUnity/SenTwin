#include "WindowsTextInput.h"
#include "ImeUnicode.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <imm.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <algorithm>
#include <cmath>
#include <optional>
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "comctl32.lib")
namespace sentwin::input {
namespace {
struct ImmLease {
    HWND window;
    HIMC context;
    explicit ImmLease(HWND w):window(w),context(ImmGetContext(w)) {}
    ~ImmLease() { if(context) ImmReleaseContext(window,context); }
};
LRESULT CALLBACK text_proc(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR ref) {
    auto* self=reinterpret_cast<WindowsTextInput*>(ref);
    bool handled=false;
    try {
        const auto result=self->message(m,a,b,handled);
        return handled ? result : DefSubclassProc(w,m,a,b);
    } catch (...) {
        self->activate(0); // Never unwind through a native callback.
        return DefSubclassProc(w,m,a,b);
    }
}
std::optional<ImeUtf8> read_string(HIMC context, DWORD flag, LONG cursor=0) {
    const LONG bytes=ImmGetCompositionStringW(context,flag,nullptr,0);
    if (bytes<0 || bytes>1024*1024 || bytes%sizeof(wchar_t)) return {};
    std::wstring text(static_cast<std::size_t>(bytes)/sizeof(wchar_t),L'\0');
    if (bytes && ImmGetCompositionStringW(context,flag,text.data(),bytes)!=bytes) return {};
    return decode_ime_utf16(std::u16string(text.begin(),text.end()),static_cast<std::size_t>(std::max(0L,cursor)));
}
}
WindowsTextInput::WindowsTextInput(GLFWwindow* w, PlatformTextInputState& state):state_(state) {
    window_=w ? glfwGetWin32Window(w) : nullptr;
    if (window_) installed_=SetWindowSubclass(static_cast<HWND>(window_),text_proc,
        reinterpret_cast<UINT_PTR>(this),reinterpret_cast<DWORD_PTR>(this))!=FALSE;
}
WindowsTextInput::~WindowsTextInput() {
    activate(0);
    if (installed_) RemoveWindowSubclass(static_cast<HWND>(window_),text_proc,reinterpret_cast<UINT_PTR>(this));
}
void WindowsTextInput::activate(std::uint64_t token) {
    if (state_.session==token) return;
    const bool cancel_native=state_.session!=0;
    state_.activate(0); // Reentrant END/RESULT cannot publish into the next field.
    if (cancel_native) cancel();
    state_.activate(token);
}
void WindowsTextInput::cancel() {
    ImmLease lease(static_cast<HWND>(window_));
    if (lease.context) ImmNotifyIME(lease.context,NI_COMPOSITIONSTR,CPS_CANCEL,0);
    state_.composing=false;
}
void WindowsTextInput::caret(TextInputRect r) {
    if (!state_.session || !std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.height)) return;
    ImmLease lease(static_cast<HWND>(window_));
    if (auto context=lease.context) {
        const auto x=static_cast<LONG>(std::clamp(r.x,-1000000.0f,1000000.0f));
        const auto y=static_cast<LONG>(std::clamp(r.y+r.height,-1000000.0f,1000000.0f));
        const auto top=static_cast<LONG>(std::clamp(r.y,-1000000.0f,1000000.0f));
        COMPOSITIONFORM composition{}; composition.dwStyle=CFS_POINT; composition.ptCurrentPos={x,y};
        ImmSetCompositionWindow(context,&composition);
        CANDIDATEFORM candidate{}; candidate.dwStyle=CFS_EXCLUDE; candidate.ptCurrentPos={x,y};
        candidate.rcArea={x,top,x+1,y};
        ImmSetCandidateWindow(context,&candidate);
    }
}
std::intptr_t WindowsTextInput::message(unsigned message, std::uintptr_t wp, std::intptr_t lp, bool& handled) {
    if (message==WM_KILLFOCUS || (message==WM_SIZE && wp==SIZE_MINIMIZED)) {
        const auto old=state_.session;
        activate(0); state_.focus_lost(old);
        return 0; // Always preserve GLFW/ImGui's lifecycle message.
    }
    if (!state_.session) return 0;
    if (message==WM_KEYDOWN && (state_.composing || wp==VK_PROCESSKEY)) state_.frame_owned=true;
    if (message==WM_IME_SETCONTEXT) {
        // Preserve system candidate UI but suppress its duplicate composition window.
        handled=true;
        return DefSubclassProc(static_cast<HWND>(window_),message,wp,lp & ~ISC_SHOWUICOMPOSITIONWINDOW);
    }
    if (message==WM_IME_STARTCOMPOSITION) {
        state_.frame_owned=true; state_.publish(PlatformTextEventKind::Start); handled=true;
    } else if (message==WM_IME_COMPOSITION) {
        state_.frame_owned=true; handled=true;
        if (lp==0) state_.publish(PlatformTextEventKind::Cancel);
        ImmLease lease(static_cast<HWND>(window_));
        if (auto context=lease.context) {
            if (lp&GCS_RESULTSTR) {
                if (auto s=read_string(context,GCS_RESULTSTR)) state_.publish(PlatformTextEventKind::Commit,std::move(s->utf8));
                else state_.publish(PlatformTextEventKind::Cancel);
            }
            if (lp&(GCS_COMPSTR|GCS_CURSORPOS)) {
                if (auto s=read_string(context,GCS_COMPSTR,ImmGetCompositionStringW(context,GCS_CURSORPOS,nullptr,0)))
                    state_.publish(PlatformTextEventKind::Update,std::move(s->utf8),s->cursor);
                else state_.publish(PlatformTextEventKind::Cancel);
            }
        }
        // Sole result owner: do not call DefWindowProc, which generates WM_IME_CHAR.
    } else if (message==WM_IME_ENDCOMPOSITION) {
        state_.frame_owned=true; state_.publish(PlatformTextEventKind::Cancel); handled=true;
    } else if (message==WM_IME_CHAR) {
        handled=true; // Never let the same native result become GLFW WM_CHAR again.
    }
    if (state_.overflowed() && (message==WM_IME_STARTCOMPOSITION || message==WM_IME_COMPOSITION)) cancel();
    return 0;
}
}
#else
namespace sentwin::input {
WindowsTextInput::WindowsTextInput(GLFWwindow*,PlatformTextInputState& s):state_(s) {}
WindowsTextInput::~WindowsTextInput()=default;
void WindowsTextInput::activate(std::uint64_t) {}
void WindowsTextInput::cancel() {}
void WindowsTextInput::caret(TextInputRect) {}
std::intptr_t WindowsTextInput::message(unsigned,std::uintptr_t,std::intptr_t,bool&) { return 0; }
}
#endif
