#include "../../src/hub/EditorStartupMonitor.h"
#include <chrono>
#include <stdexcept>
#include <iostream>

void require(bool value, const char* text) { if (!value) throw std::runtime_error(text); }
int main() {
    namespace s = nexus::core::startup;
    using namespace nexus::hub;
    const auto root = std::filesystem::temp_directory_path() /
        (L"启动 状态-" + std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    const auto path = root / "startup.json";
    s::Status initial{std::string(32, 'a'), "project-a"};
    require(s::write(path, initial), "initial atomic write");
    require(!s::configure(path, std::string(32, 'b')), "wrong token configured");
    require(s::configure(path, initial.token), "configure own channel");
    s::report("Loading startup scene");
    s::Status read;
    require(s::read(path, read) && read.stage == "Loading startup scene", "progress read");
    const auto pid = read.pid;
    require(startup_outcome(read, initial.token, "project-a", pid, true, 1) == StartupOutcome::Waiting, "not ready prematurely");
    s::report("Ready", "ready");
    require(s::read(path, read), "ready read");
    require(startup_outcome(read, initial.token, "project-a", pid, true, 2) == StartupOutcome::Ready, "ready accepted");
    require(startup_outcome(read, initial.token, "project-b", pid, true, 2) == StartupOutcome::Waiting, "cross-project rejected");
    require(startup_outcome(read, std::string(32, 'b'), "project-a", pid, true, 2) == StartupOutcome::Waiting, "stale token rejected");
    require(startup_outcome(read, initial.token, "project-a", pid+1, true, 2) == StartupOutcome::Waiting, "stale pid rejected");
    s::report("late failure", "failed", "must not overwrite ready");
    require(s::read(path, read) && read.state == "ready", "ready terminal");
    read.state = "failed"; read.detail = "shader missing 中文";
    require(startup_outcome(read, initial.token, "project-a", pid, true, 3) == StartupOutcome::Failed, "failure while exiting");
    require(startup_outcome({}, initial.token, "project-a", pid, false, 3) == StartupOutcome::Exited, "early exit");
    require(startup_outcome({}, initial.token, "project-a", pid, true, 180) == StartupOutcome::TimedOut, "timeout");
    require(s::write(path, read) && s::read(path, read) && read.detail == "shader missing 中文", "unicode detail roundtrip");
    { std::ofstream damaged(path); damaged << "{broken"; }
    require(!s::read(path, read), "corrupt status rejected");
    require(!s::write(root / "missing" / "startup.json", initial), "write failure reported");
    std::filesystem::remove(path);
    std::filesystem::remove(root);
    std::cout << "Startup progress tests passed\n";
}
