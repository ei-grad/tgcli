#pragma once

#include "common/config.hpp"
#include "core/td_runtime.hpp"

#include <memory>
#include <string>

namespace tgcli::core {
class TdClient;
}

namespace tgcli::daemon {
class ConfigRuntime;

// The daemon owns one service per account. No background work is admitted by
// the in-process CLI path.
class AutoDownloadService final {
  public:
    AutoDownloadService(core::TdClient& client, ConfigRuntime& config, std::string account,
                        std::string data_dir, std::string state_dir);
    ~AutoDownloadService();
    AutoDownloadService(const AutoDownloadService&) = delete;
    AutoDownloadService& operator=(const AutoDownloadService&) = delete;
    void stop();

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] bool auto_download_chat_matches(const config::AutoDownloadRule& rule,
                                              const core::TdChat& chat);

} // namespace tgcli::daemon
