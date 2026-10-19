#include "../../src/core/FrameDiagnostics.h"

#include <cstdlib>
#include <iostream>
#include <new>

static size_t allocation_count = 0;
static size_t report_count = 0;
void* operator new(std::size_t bytes) {
    ++allocation_count;
    if (auto* value = std::malloc(bytes ? bytes : 1)) return value;
    throw std::bad_alloc();
}
void operator delete(void* value) noexcept { std::free(value); }
void operator delete(void* value, std::size_t) noexcept { std::free(value); }

using namespace nexus::core::diagnostics;
bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}
int main() {
    bool passed = true;
    Window window;
    std::array<double, stage_count> phases{};
    std::array<uint64_t, counter_count> counts{};
    phases[0] = 2.0;
    counts[0] = 1;
    for (size_t i = 1; i <= 100; ++i) window.record(static_cast<double>(i), phases, counts);
    const auto summary = window.summary(0);
    passed &= require(summary.p50 == 50 && summary.p95 == 95 && summary.maximum == 100,
        "Nearest-rank frame percentiles are incorrect");
    passed &= require(window.counters[0] == 100 && window.summary(stage_count).maximum == 98,
        "Counters or unattributed residual are incorrect");
    Window reference_window;
    for (size_t i = 1; i <= 100; ++i) {
        std::array<double, stage_count> split{};
        split[static_cast<size_t>(Stage::References)] = static_cast<double>(i);
        split[static_cast<size_t>(Stage::InFlightReferences)] = 100.0 - i;
        reference_window.record(100.0, split, {});
    }
    const auto references = reference_window.summary_sum(static_cast<size_t>(Stage::References) + 1,
        static_cast<size_t>(Stage::InFlightReferences) + 1);
    passed &= require(references.p50 == 100 && references.p95 == 100 && references.maximum == 100,
        "Reference percentiles added phase percentiles instead of summing original frames");
    window.reset();
    std::array<double, stage_count> group_stages{};
    group_stages[static_cast<size_t>(Stage::DemandSources)] = 100;
    window.record(101, group_stages, {});
    group_stages = {};
    group_stages[static_cast<size_t>(Stage::DemandPriority)] = 100;
    window.record(101, group_stages, {});
    passed &= require(window.summary_stages(std::array{
        Stage::DemandSources, Stage::DemandPriority}).p95 == 100,
        "Demand aggregate summed separate percentiles, not per-frame exclusive times");
    window.reset();
    passed &= require(window.summary(0).maximum == 0 && window.frames == 0,
        "Empty/reset window retained old values");
    for (size_t i = 1; i <= 300; ++i) window.record(static_cast<double>(i), {}, {});
    passed &= require(window.size == 256 && window.frames == 300 && window.summary(0).maximum == 300,
        "Rolling capacity or frame count is incorrect");
    {
        Frame disabled(false, nullptr);
        Scope scope(Stage::References);
        ResidencyDetails details;
        Scope skipped(Stage::ResidencyPageLookup, residency_details);
        count(Counter::ExtractHit);
        passed &= require(!state.active && state.depth == 0, "Disabled diagnostics activated timing");
    }
    const auto allocation_begin = allocation_count;
    for (size_t i = 0; i < 100; ++i) {
        Frame frame(true, nullptr);
        context(3, false, true);
        Scope parent(Stage::CommandRecord);
        {
            Scope child(Stage::Visibility);
            count(Counter::VisibilityHit);
        }
        {
            Scope model(Stage::SceneModelRecord);
            Scope traversal(Stage::DrawTraversal);
            count(Counter::SubmitBatchVisit, 10);
            Scope binding(Stage::PipelineBufferBind);
        }
        parent.finish();
        parent.finish(); // idempotent explicit end
        {
            Scope residency(Stage::DemandResidency);
            ResidencyDetails details;
            passed &= require(residency_details, "Enabled residency detail scope was not active");
            Scope range(Stage::ResidencyRange, residency_details);
            Scope lookup(Stage::ResidencyPageLookup, residency_details);
            count(Counter::ResidencyRangeChecks);
        }
        passed &= require(!residency_details, "Residency detail scope escaped its parent traversal");
    }
    const auto& result = state.windows[11];
    passed &= require(allocation_count == allocation_begin, "Frame hot path allocated heap memory");
    passed &= require(result.frames == 100 && result.counters[2] == 100 && state.depth == 0,
        "Nested scopes or context counters leaked between frames");
    passed &= require(result.counters[static_cast<size_t>(Counter::SubmitBatchVisit)] == 1000 &&
        record_counter_names.size() == counter_count - static_cast<size_t>(Counter::SceneModelPass),
        "Command-record counter amount/schema is incorrect");
    for (size_t i = 0; i < result.size; ++i) {
        double sum = 0;
        for (size_t column = 1; column <= stage_count; ++column) sum += result.samples[i][column];
        passed &= require(std::abs(sum - result.samples[i][0]) < 1e-6,
            "Exclusive stages double counted nested work or lost frame time");
    }
    state.last_report = Clock::now() - std::chrono::seconds(6);
    const auto reporter = +[](unsigned, const Window&) { ++report_count; };
    { Frame frame(true, reporter); context(1, true, true); }
    const auto reported = report_count;
    { Frame frame(true, reporter); context(1, true, true); }
    passed &= require(reported > 0 && report_count == reported,
        "Reporting did not enforce the five-second interval");
    passed &= require(state.windows[13].frames == 1,
        "Context windows did not reset after reporting");
    return passed ? 0 : 1;
}
