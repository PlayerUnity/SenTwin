#pragma once

#include <cstddef>
#include <cstdint>

namespace sentwin::core {

// Value-only admission/accounting for non-preemptible work. Time is supplied by
// the consumer's monotonic clock so tests do not depend on sleeps or CPU speed.
struct FrameWorkBudget {
    size_t item_limit;
    uint64_t byte_limit;
    double time_limit_ms;
    size_t items = 0;
    uint64_t bytes = 0;
    bool overrun = false;

    bool can_start(uint64_t next_bytes, double elapsed_ms) const {
        // One oversized operation can always progress in an otherwise empty
        // frame. Backpressure from another queue is a separate admission rule.
        return items == 0 || (items < item_limit && elapsed_ms < time_limit_ms &&
            bytes <= byte_limit && next_bytes <= byte_limit - bytes);
    }
    void finish(uint64_t actual_bytes, double elapsed_ms) {
        ++items;
        bytes += actual_bytes;
        overrun = overrun || items > item_limit || bytes > byte_limit || elapsed_ms > time_limit_ms;
    }
};

} // namespace sentwin::core
