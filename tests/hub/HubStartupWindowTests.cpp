#include "../../src/hub/HubStartupWindow.h"
#include "../../src/hub/HubStartupPlacement.h"
#include <stdexcept>
#include <iostream>
#ifdef _WIN32
#include "../../src/hub/EditorStartupMonitor.h"
#define NOMINMAX
#include <windows.h>
#endif
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
#ifdef _WIN32
namespace {
using namespace std::chrono_literals;

template<class Check>
bool until(Check&& check, std::chrono::milliseconds timeout = 6s) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do {
        if (check()) return true;
        std::this_thread::sleep_for(10ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

BOOL CALLBACK find_splash(HWND window, LPARAM value) {
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    wchar_t type[40]{};
    if (pid == GetCurrentProcessId() && IsWindowVisible(window) &&
        GetClassNameW(window, type, 40) && std::wstring_view(type) == L"HubStartupSplash") {
        *reinterpret_cast<HWND*>(value) = window;
        return FALSE;
    }
    return TRUE;
}

HWND visible_splash() {
    HWND found{};
    EnumWindows(find_splash, reinterpret_cast<LPARAM>(&found));
    return found;
}

void independent_handoff_test() {
    using namespace sentwin::hub;
    namespace startup = sentwin::core::startup;
    USEROBJECTFLAGS flags{};
    DWORD size{};
    if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), &size) ||
        (flags.dwFlags & WSF_VISIBLE) == 0) {
        std::cout << "Native handoff not run: no interactive Windows desktop\n";
        return;
    }
    const auto path = std::filesystem::temp_directory_path() /
        ("startup-window-" + std::to_string(GetCurrentProcessId()) + "-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    struct RemoveFile {
        std::filesystem::path path;
        ~RemoveFile() { std::error_code ec; std::filesystem::remove(path, ec); }
    } remove{path};
    const std::string token(32, 'a'), project = "startup-window-fixture";
    startup::Status state{token, project, "initializing", "Preparing first frame", {}, startup::process_id()};
    check(startup::write(path, state), "Write test startup channel");
    auto watch = std::make_shared<EditorStartupWatch>(path, token, project, state.pid);
    HubStartupWindow splash;
    splash.configure(std::filesystem::path(SENTWIN_TEST_SOURCE_ROOT)/"assets/hub/fonts/SourceHanSansSC-Medium.otf");
    check(splash.update(true, false, "PBR Lab", "Starting Editor", "", true, true, watch), "Native splash started");
    check(until([] { return visible_splash() != nullptr; }), "Native splash visible before Ready");
    check(GetWindowThreadProcessId(visible_splash(), nullptr) != GetCurrentThreadId(), "Native splash owns an independent message loop");

    // No more Hub frames/events are serviced here. Only the launch channel
    // changes, just as when the Editor becomes visible while Hub is blocked.
    state.state = "ready"; state.stage = "Ready";
    state.token = std::string(32, 'b');
    check(startup::write(path, state), "Write stale Ready");
    check(!until([&] { return !visible_splash() || watch->snapshot().finished; }, 450ms), "Stale token cannot close the splash");
    state.token = token;
    check(startup::write(path, state), "Write matching Ready");
    check(until([] { return visible_splash() == nullptr; }), "Matching Ready closes splash without a Hub frame");
    check(splash.update(true, false, "PBR Lab", "Preparing first frame", "", true, true, watch), "Cached starting frame submitted");
    check(!until([] { return visible_splash() != nullptr; }, 450ms), "Cached initializing frame cannot reopen a ready splash");
    // A later real failure must still show; the handle must never be reused
    // for a stale starting snapshot of the already-ready launch.
    splash.update(false, true, "PBR Lab", "Startup failed", "test failure", true, true);
    check(until([] { return visible_splash() != nullptr; }), "Failure remains visible for dismissal");
    splash.close();
    check(!visible_splash(), "Shutdown removes the native window");
}
}
#endif
int main(){
    using namespace sentwin::hub;
    for(float dpi:{1.f,1.25f,1.5f,2.f})for(bool failed:{false,true}){
        const auto p=startup_placement(-1920,40,1920,1000,dpi,failed);
        check(std::abs((p.x+ p.width/2)-(-960))<=1,"Screen horizontal center");
        check(std::abs((p.y+ p.height/2)-540)<=1,"Work area vertical center");
        check(p.width<=1888 && p.height<=968,"Fits work area at high DPI");
        check(p.x>=-1920 && p.y>=40,"Negative monitor origin handled");
    }
#ifdef _WIN32
    int w=0,h=0;std::vector<unsigned char> pixels;
    check(load_hub_brand(std::filesystem::path(SENTWIN_TEST_SOURCE_ROOT)/"assets/hub/icons/hub-brand.png",w,h,pixels),"Packaged brand source decodes");
    check(w>0 && h>0 && pixels.size()==size_t(w)*h*4,"Brand RGBA dimensions");
    check(!load_hub_brand(std::filesystem::path(SENTWIN_TEST_SOURCE_ROOT)/"missing-logo.png",w,h,pixels),"Missing logo safe fallback");
    independent_handoff_test();
#endif
    std::cout<<"Startup placement and brand tests passed\n";
}
