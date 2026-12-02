#pragma once

#include <atomic>
#include <cstddef>
#include <memory>

namespace sentwin::editor::preview {
inline constexpr size_t preview_mib = 1024u * 1024u;
struct PreviewPreparationLimits {
    size_t working_bytes = 64u * preview_mib;
    size_t result_bytes = 32u * preview_mib;
    size_t geometry_bytes = 8u * preview_mib;
    size_t draw_items = 16384;
    std::shared_ptr<std::atomic<bool>> cancelled;
};

// Shared only for accounting, never an asset/cache authority. A lease may
// outlive the service when a renderer or Inspector still owns CPU output.
struct PreviewMemoryAccount {
    std::atomic<size_t> bytes{0};
    size_t limit = 0;
};
class PreviewMemoryLease {
public:
    static std::shared_ptr<PreviewMemoryLease> acquire(
        const std::shared_ptr<PreviewMemoryAccount>& account, size_t bytes) {
        auto used = account->bytes.load();
        do {
            if (used > account->limit || bytes > account->limit - used) return {};
        } while (!account->bytes.compare_exchange_weak(used, used + bytes));
        PreviewMemoryLease* lease=nullptr;
        try { lease=new PreviewMemoryLease(account, bytes); }
        catch(...) { account->bytes.fetch_sub(bytes);throw; }
        // If shared_ptr's control-block allocation fails it deletes lease,
        // whose destructor rolls back exactly once.
        return std::shared_ptr<PreviewMemoryLease>(lease);
    }
    ~PreviewMemoryLease() { account_->bytes.fetch_sub(bytes_); }
    PreviewMemoryLease(const PreviewMemoryLease&) = delete;
private:
    PreviewMemoryLease(std::shared_ptr<PreviewMemoryAccount> account, size_t bytes)
        : account_(std::move(account)), bytes_(bytes) {}
    std::shared_ptr<PreviewMemoryAccount> account_;
    size_t bytes_;
};
}
