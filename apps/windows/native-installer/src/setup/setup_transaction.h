#pragma once
// Replaces installed files as one unit using a staging folder and rollback journal.

#include <functional>
#include <string>
#include <vector>

namespace openuu::setup {

class FileTransaction {
public:
    using Recovery = std::function<bool(std::wstring&)>;
    explicit FileTransaction(std::wstring app_dir, Recovery recovery = {});

    const std::wstring& StagingDir() const { return staging_; }
    bool Begin(std::wstring& error);
    bool Commit(const std::vector<std::wstring>& files, std::wstring& error,
                const std::vector<std::wstring>& remove = {}, Recovery before_commit = {});
    void Finish();
    void Abort();

    static bool RecoverInterrupted(const std::wstring& app_dir, std::wstring& error, Recovery recovery = {});

private:
    static bool RecoverJournal(const std::wstring& app_dir, std::wstring& error, Recovery recovery, bool interrupted);
    bool Rollback(size_t done, std::wstring& error);
    Recovery recovery_;
    std::wstring app_, work_, staging_, backup_, journal_;
    struct Step { std::wstring rel; bool had_old; };
    std::vector<Step> steps_;
};

}  // namespace openuu::setup
