#include "ScriptCompileJob.h"

#include "../core/Utf8Path.h"
#include "ScriptSourceState.h"

#include <chrono>
#include <fstream>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#elif defined(__linux__)
#include <spawn.h>
#include <signal.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
extern char** environ;
#endif

namespace {

using Clock = std::chrono::steady_clock;

std::uint64_t file_size_or_zero(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    return error ? 0 : static_cast<std::uint64_t>(size);
}

#ifdef _WIN32
std::wstring quote_argument(const std::filesystem::path& path) {
    std::wstring value = path.wstring();
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t character : value) {
        if (character == L'\\') {
            ++slashes;
            continue;
        }
        if (character == L'\"') {
            result.append(slashes * 2 + 1, L'\\');
            result.push_back(character);
        } else {
            result.append(slashes, L'\\');
            result.push_back(character);
        }
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    result.push_back(L'\"');
    return result;
}

class NativeHandle {
public:
    NativeHandle() = default;
    explicit NativeHandle(HANDLE value) : value_(value) {}
    ~NativeHandle() { reset(); }
    NativeHandle(const NativeHandle&) = delete;
    NativeHandle& operator=(const NativeHandle&) = delete;
    HANDLE get() const { return value_; }
    HANDLE release() { return std::exchange(value_, nullptr); }
    void reset(HANDLE value = nullptr) {
        if (value_ && value_ != INVALID_HANDLE_VALUE) CloseHandle(value_);
        value_ = value;
    }
    explicit operator bool() const {
        return value_ && value_ != INVALID_HANDLE_VALUE;
    }
private:
    HANDLE value_ = nullptr;
};
#endif

} // namespace

namespace sentwin::editor {

const char* script_compile_job_state_name(ScriptCompileJobState state) {
    switch (state) {
    case ScriptCompileJobState::Idle: return "Idle";
    case ScriptCompileJobState::Queued: return "Queued";
    case ScriptCompileJobState::CollectingSources: return "CollectingSources";
    case ScriptCompileJobState::Compiling: return "Compiling";
    case ScriptCompileJobState::Publishing: return "Publishing";
    case ScriptCompileJobState::Completed: return "Completed";
    case ScriptCompileJobState::Failed: return "Failed";
    case ScriptCompileJobState::Cancelled: return "Cancelled";
    }
    return "Unknown";
}

bool ScriptCompileJob::CancellationToken::cancelled() const {
    return !control_ || control_->cancel_requested.load();
}

ScriptCompileJob::ScriptCompileJob(Runner runner)
    : runner_(std::move(runner)), control_(std::make_shared<Control>()) {}

ScriptCompileJob::~ScriptCompileJob() {
    request_cancel();
    if (future_.valid()) future_.wait();
}

bool ScriptCompileJob::start(
    ScriptCompileRequest request,
    std::string* error) {
    if (busy() || future_.valid()) {
        if (error) *error = "A C# Script compilation is already active";
        return false;
    }
    if (request.project_uuid.empty() || request.project_generation == 0 ||
        request.compile_generation == 0 || request.project_root.empty() ||
        request.temp_root.empty() || request.output_directory.empty() ||
        request.script_core_assembly.empty() ||
        request.compiler_executable.empty() ||
        !request.project_root.is_absolute() ||
        !request.temp_root.is_absolute() ||
        !request.output_directory.is_absolute() ||
        !request.script_core_assembly.is_absolute() ||
        !request.compiler_executable.is_absolute()) {
        if (error) *error = "C# Script compilation paths and generations are incomplete";
        return false;
    }
    control_->cancel_requested.store(false);
    control_->diagnostics.queue(core::diagnostics::TaskType::ScriptCompile,
        {core::diagnostics::diagnostic_identity(request.project_uuid.c_str()),0,request.project_generation,request.compile_generation});
    control_->state.store(ScriptCompileJobState::Queued);
    try {
        future_ = std::async(
            std::launch::async, &ScriptCompileJob::run, control_,
            std::move(request), runner_);
    } catch (const std::exception& exception) {
        control_->state.store(ScriptCompileJobState::Failed);
        control_->diagnostics.finish(core::diagnostics::TaskState::Failed,core::diagnostics::TaskReason::DataOrIoError);
        if (error) *error = exception.what();
        return false;
    }
    return true;
}

void ScriptCompileJob::request_cancel() {
    if (!busy()) return;
    control_->diagnostics.cancel_requested();
    control_->cancel_requested.store(true);
#ifdef _WIN32
    std::scoped_lock lock(control_->process_mutex);
    if (control_->process_handle)
        TerminateProcess(static_cast<HANDLE>(control_->process_handle), 130);
#elif defined(__linux__)
    std::scoped_lock lock(control_->process_mutex);
    if (control_->process_id > 0) kill(control_->process_id, SIGKILL);
#endif
}

ScriptCompileJobState ScriptCompileJob::state() const {
    return control_->state.load();
}

bool ScriptCompileJob::busy() const {
    // A worker may publish its terminal state just before std::future becomes
    // ready. Keep the slot occupied until take_result() consumes that future;
    // otherwise a debounced replacement can race start() and be lost.
    if (future_.valid()) return true;
    const auto value = state();
    return value == ScriptCompileJobState::Queued ||
        value == ScriptCompileJobState::CollectingSources ||
        value == ScriptCompileJobState::Compiling ||
        value == ScriptCompileJobState::Publishing;
}

bool ScriptCompileJob::result_ready() const {
    return future_.valid() &&
        future_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

std::optional<ScriptCompileResult> ScriptCompileJob::take_result() {
    if (!result_ready()) return std::nullopt;
    core::diagnostics::TaskCommit diagnostic_commit(control_->diagnostics);
    ScriptCompileResult result = future_.get();
    control_->diagnostics.finish(result.success ? core::diagnostics::TaskState::Completed :
        result.cancelled ? core::diagnostics::TaskState::Cancelled : core::diagnostics::TaskState::Failed,
        result.success ? core::diagnostics::TaskReason::None : core::diagnostics::TaskReason::DataOrIoError);
    control_->state.store(ScriptCompileJobState::Idle);
    return result;
}

ScriptCompileResult ScriptCompileJob::run(
    std::shared_ptr<Control> control,
    ScriptCompileRequest request,
    Runner runner) {
    ScriptCompileResult result;
    core::diagnostics::TaskAttempt diagnostic_attempt(control->diagnostics, [&]() noexcept {
        using State = core::diagnostics::TaskState;
        const auto state = control->state.load();
        return state == ScriptCompileJobState::Completed ? State::AwaitingCommit : state == ScriptCompileJobState::Cancelled ? State::Cancelled : State::Failed;
    });
    result.project_uuid = request.project_uuid;
    result.project_generation = request.project_generation;
    result.compile_generation = request.compile_generation;
    result.metrics.source_count = request.sources.size();
    try {
        if (control->cancel_requested.load()) {
            result.cancelled = true;
            control->state.store(ScriptCompileJobState::Cancelled);
            return result;
        }
        control->state.store(ScriptCompileJobState::CollectingSources);
        const auto started = Clock::now();
        control->state.store(ScriptCompileJobState::Compiling);
        result = runner
            ? runner(request, CancellationToken(control))
            : run_process(request, CancellationToken(control));
        result.project_uuid = request.project_uuid;
        result.project_generation = request.project_generation;
        result.compile_generation = request.compile_generation;
        result.metrics.source_count = request.sources.size();
        if (result.metrics.compile_ms <= 0.0) {
            result.metrics.compile_ms = std::chrono::duration<double, std::milli>(
                Clock::now() - started).count();
        }
        result.metrics.diagnostic_count = result.diagnostics.size();
        if (control->cancel_requested.load() || result.cancelled) {
            result.success = false;
            result.cancelled = true;
            control->state.store(ScriptCompileJobState::Cancelled);
        } else if (result.success) {
            control->state.store(ScriptCompileJobState::Publishing);
            result.metrics.output_bytes =
                file_size_or_zero(result.assembly_path) +
                file_size_or_zero(result.pdb_path) +
                file_size_or_zero(result.manifest_path);
            control->state.store(ScriptCompileJobState::Completed);
        } else {
            control->state.store(ScriptCompileJobState::Failed);
        }
    } catch (const std::exception& exception) {
        result.error = exception.what();
        control->state.store(ScriptCompileJobState::Failed);
    } catch (...) {
        result.error = "Unknown exception in C# Script compilation job";
        control->state.store(ScriptCompileJobState::Failed);
    }
    return result;
}

ScriptCompileResult ScriptCompileJob::run_process(
    const ScriptCompileRequest& request,
    const CancellationToken& cancellation) {
    ScriptCompileResult result;
    result.project_uuid = request.project_uuid;
    result.project_generation = request.project_generation;
    result.compile_generation = request.compile_generation;
    result.metrics.source_count = request.sources.size();

    const std::filesystem::path request_root =
        request.temp_root / "ScriptCompileRequests";
    std::error_code filesystem_error;
    std::filesystem::create_directories(request_root, filesystem_error);
    if (filesystem_error) {
        result.error = "Cannot create Script compile request directory: " +
            filesystem_error.message();
        return result;
    }
    const std::string stem = std::to_string(request.compile_generation);
    const std::filesystem::path request_path = request_root / (stem + ".json");
    const std::filesystem::path stdout_path = request_root / (stem + ".result.json");
    const std::filesystem::path stderr_path = request_root / (stem + ".stderr.log");
    nlohmann::json sources = nlohmann::json::array();
    for (const auto& source : request.sources) {
        sources.push_back({
            {"assetUuid", source.asset_uuid},
            {"path", sentwin::core::path_to_utf8(source.path)}});
    }
    const nlohmann::json document{
        {"projectUuid", request.project_uuid},
        {"projectRoot", sentwin::core::path_to_utf8(request.project_root)},
        {"sources", std::move(sources)},
        {"scriptCoreAssemblyPath", sentwin::core::path_to_utf8(request.script_core_assembly)},
        {"outputDirectory", sentwin::core::path_to_utf8(request.output_directory)},
        {"previousManifestPath", sentwin::core::path_to_utf8(request.previous_manifest)},
        {"requestGeneration", request.compile_generation},
        {"buildConfiguration", request.build_configuration}};
    {
        std::ofstream stream(request_path, std::ios::binary | std::ios::trunc);
        if (!stream) {
            result.error = "Cannot write C# Script compilation request";
            return result;
        }
        stream << document.dump(2);
    }
    if (cancellation.cancelled()) {
        result.cancelled = true;
        return result;
    }

#ifdef _WIN32
    NativeHandle stdout_file(CreateFileW(stdout_path.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    NativeHandle stderr_file(CreateFileW(stderr_path.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!stdout_file || !stderr_file) {
        result.error = "Cannot create C# Script compiler output files";
        return result;
    }
    SetHandleInformation(stdout_file.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(stderr_file.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = stdout_file.get();
    startup.hStdError = stderr_file.get();
    PROCESS_INFORMATION process{};
    std::wstring command = quote_argument(request.compiler_executable) + L" " +
        quote_argument(request_path);
    const BOOL created = CreateProcessW(
        request.compiler_executable.c_str(), command.data(), nullptr, nullptr,
        TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    if (!created) {
        result.error = "Cannot start SenTwin.ScriptCompiler (Win32 error " +
            std::to_string(GetLastError()) + ")";
        return result;
    }
    NativeHandle thread(process.hThread);
    NativeHandle process_handle(process.hProcess);
    {
        std::scoped_lock lock(cancellation.control_->process_mutex);
        cancellation.control_->process_handle = process_handle.get();
    }
    WaitForSingleObject(process_handle.get(), INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(process_handle.get(), &exit_code);
    {
        std::scoped_lock lock(cancellation.control_->process_mutex);
        cancellation.control_->process_handle = nullptr;
    }
    stdout_file.reset();
    stderr_file.reset();
    if (cancellation.cancelled() || exit_code == 130) {
        result.cancelled = true;
        return result;
    }
#elif defined(__linux__)
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, stdout_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, stderr_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    std::string executable = request.compiler_executable.string();
    std::string request_argument = request_path.string();
    char* arguments[] = {executable.data(), request_argument.data(), nullptr};
    std::vector<std::string> environment;
    for (char** entry = environ; entry && *entry; ++entry) {
        const std::string value(*entry);
        if (!request.dotnet_root.empty() && value.starts_with("DOTNET_ROOT")) continue;
        environment.push_back(value);
    }
    if (!request.dotnet_root.empty()) environment.push_back("DOTNET_ROOT=" + request.dotnet_root.string());
    std::vector<char*> environment_pointers;
    for (auto& entry : environment) environment_pointers.push_back(entry.data());
    environment_pointers.push_back(nullptr);
    pid_t child = 0;
    int status = 0;
    {
        // Serialize registration/reaping with cancellation so a reused PID is
        // never signalled, and a cancellation before spawn cannot be lost.
        std::scoped_lock lock(cancellation.control_->process_mutex);
        if (cancellation.cancelled()) {
            posix_spawn_file_actions_destroy(&actions);
            result.cancelled = true;
            return result;
        }
        const int code = posix_spawn(&child, executable.c_str(), &actions, nullptr, arguments, environment_pointers.data());
        posix_spawn_file_actions_destroy(&actions);
        if (code != 0) {
            result.error = "Cannot start SenTwin.ScriptCompiler: " + std::string(std::strerror(code));
            return result;
        }
        cancellation.control_->process_id = child;
    }
    for (;;) {
        {
            std::scoped_lock lock(cancellation.control_->process_mutex);
            const auto waited = waitpid(child, &status, WNOHANG);
            if (waited == child || (waited < 0 && errno != EINTR)) {
                cancellation.control_->process_id = 0;
                if (waited < 0) {
                    result.error = "Cannot wait for SenTwin.ScriptCompiler";
                    return result;
                }
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (cancellation.cancelled()) { result.cancelled = true; return result; }
    if (!WIFEXITED(status)) {
        result.error = "SenTwin.ScriptCompiler terminated by signal";
        return result;
    }
#else
    result.error = "SenTwin.ScriptCompiler process launch is not implemented on this platform";
    return result;
#endif

    try {
        std::ifstream stream(stdout_path, std::ios::binary);
        if (!stream) {
            result.error = "SenTwin.ScriptCompiler did not produce a structured result";
            return result;
        }
        const auto response = nlohmann::json::parse(stream);
        const std::string status = response.value("status", "InternalError");
        result.success = status == "Success";
        result.cancelled = status == "Cancelled";
        result.error = response.value("message", std::string{});
        result.assembly_path = sentwin::core::path_from_utf8(
            response.value("assemblyPath", std::string{}));
        result.pdb_path = sentwin::core::path_from_utf8(
            response.value("pdbPath", std::string{}));
        result.manifest_path = sentwin::core::path_from_utf8(
            response.value("manifestPath", std::string{}));
        for (const auto& item : response.value(
                 "diagnostics", nlohmann::json::array())) {
            result.diagnostics.push_back({
                item.value("assetUuid", std::string{}),
                sentwin::core::path_from_utf8(item.value("path", std::string{})),
                item.value("line", 0), item.value("column", 0),
                item.value("errorCode", std::string{}),
                item.value("message", std::string{}),
                item.value("severity", std::string{})});
        }
        if (result.success) {
            const auto expected = request.output_directory.lexically_normal();
            if (result.assembly_path.lexically_normal() != expected / "ProjectScripts.dll" ||
                result.pdb_path.lexically_normal() != expected / "ProjectScripts.pdb" ||
                result.manifest_path.lexically_normal() != expected / "ScriptManifest.json")
                throw std::runtime_error("Compiler returned paths outside its output generation.");
            const auto sources = collect_script_sources(request.project_root / "Assets");
            std::ifstream manifest_stream(result.manifest_path);
            const auto manifest = nlohmann::json::parse(manifest_stream);
            if (manifest.at("projectUuid").get<std::string>() != request.project_uuid ||
                manifest.at("generation").get<std::uint64_t>() != request.compile_generation)
                throw std::runtime_error("Compiler returned an expired Project/Generation.");
            if (!script_manifest_current(request.project_root, result.manifest_path,
                    request.script_core_assembly, sources, result.error)) {
                result.success = false;
                result.sources_changed = result.error.find("source") != std::string::npos;
            }
        }
    } catch (const std::exception& exception) {
        result.success = false;
        result.error = std::string("Invalid SenTwin.ScriptCompiler result: ") +
            exception.what();
    }
    return result;
}

} // namespace sentwin::editor
