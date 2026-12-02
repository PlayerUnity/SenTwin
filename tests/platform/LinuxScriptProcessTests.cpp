#include "editor/ScriptCompileJob.h"
#include <chrono>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <signal.h>

using namespace std::chrono_literals;
namespace fs = std::filesystem;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct Directory {
    fs::path path = fs::temp_directory_path() / ("sentwin-script-process-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Directory() { fs::create_directory(path); }
    ~Directory() { std::error_code error; fs::remove_all(path, error); }
};
auto wait_result(sentwin::editor::ScriptCompileJob& job) {
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!job.result_ready() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(5ms);
    require(job.result_ready(), "Script process did not settle within two seconds");
    return job.take_result();
}
int main(int argc, char** argv) {
    try {
        require(argc == 2, "Missing compiler fixture");
        Directory directory;
        sentwin::editor::ScriptCompileRequest request;
        request.project_uuid = "script-process-test";
        request.project_generation = request.compile_generation = 1;
        request.project_root = request.temp_root = directory.path;
        request.output_directory = directory.path / "output";
        request.script_core_assembly = directory.path / "SenTwin.ScriptCore.dll";
        request.compiler_executable = fs::absolute(argv[1]);
        sentwin::editor::ScriptCompileJob job;
        require(job.start(request), "Cannot start compiler fixture");
        const auto marker = directory.path / "ScriptCompileRequests/1.json.pid";
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        int pid = 0;
        while (pid == 0 && std::chrono::steady_clock::now() < deadline) {
            std::ifstream(marker) >> pid;
            if (!pid) std::this_thread::sleep_for(5ms);
        }
        require(pid > 0, "Missing compiler process identity");
        job.request_cancel();
        const auto cancelled = wait_result(job);
        require(cancelled && cancelled->cancelled && !cancelled->success, "Cancellation reported success");
        require(kill(pid, 0) == -1 && errno == ESRCH, "Cancelled compiler was not reaped");

        request.compile_generation = 2;
        require(job.start(request), "Cannot reuse the job after cancellation");
        job.request_cancel();
        require(wait_result(job)->cancelled, "Immediate cancellation was lost during spawn");

        request.compile_generation = 3;
        request.compiler_executable = directory.path / "missing-compiler";
        require(job.start(request), "Cannot queue missing compiler diagnostic");
        const auto failed = wait_result(job);
        require(failed && !failed->success && !failed->error.empty(), "Missing executable did not report failure");
        require(!fs::exists(request.output_directory), "Process failure created a published output");
        std::cout << "Linux script process cancellation checks passed\n";
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
