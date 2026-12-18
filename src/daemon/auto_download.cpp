#include "daemon/auto_download.hpp"

#include "common/paths.hpp"
#include "core/td_client.hpp"
#include "daemon/config_runtime.hpp"
#include "daemon/download_domain.hpp"
#include "daemon/download_filesystem.hpp"
#include "daemon/fetch_domain.hpp"
#include "daemon/rate_limit.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fcntl.h>
#include <filesystem>
#include <future>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace tgcli::daemon {
namespace {
using namespace std::chrono_literals;
using config::AutoDownloadRule;
using core::TdValue;
using nlohmann::json;
using Clock = std::chrono::steady_clock;
constexpr auto kSweepInterval = 5min;
constexpr auto kRetryInterval = 30s;
constexpr std::int64_t kOverlapSeconds = 120;
constexpr std::size_t kQueueCapacity = 4096;
constexpr std::string_view kStateName = "auto-download.json";
constexpr std::string_view kTempName = ".auto-download.json.tmp";

struct Checkpoint {
    std::int64_t start = 0;
    std::int64_t through = 0;
    std::map<std::int64_t, std::int64_t> pending;
};
struct Checkpoints {
    std::int64_t user = 0;
    std::map<std::string, Checkpoint> rules;
};
struct Locator {
    std::int64_t chat = 0;
    std::int64_t message = 0;
    std::int32_t date = 0;
    bool outgoing = false;
    std::uint64_t generation = 0;
};

class Descriptor {
  public:
    explicit Descriptor(int fd) : fd_(fd) {}
    ~Descriptor() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    [[nodiscard]] int get() const {
        return fd_;
    }
    explicit operator bool() const {
        return fd_ >= 0;
    }

  private:
    int fd_;
};

bool private_file(int fd) {
    struct stat status {};
    return ::fstat(fd, &status) == 0 && S_ISREG(status.st_mode) && status.st_uid == ::getuid() &&
           (status.st_mode & 0777) == 0600 && status.st_nlink == 1;
}

Descriptor open_state_directory(const std::string& directory) {
    return Descriptor(::open(directory.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW));
}

std::optional<Checkpoints> load_checkpoints(const std::string& directory) {
    const auto parent = open_state_directory(directory);
    if (!parent) {
        return std::nullopt;
    }
    const Descriptor fd(
        ::openat(parent.get(), kStateName.data(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (!fd) {
        return errno == ENOENT ? std::optional<Checkpoints>{Checkpoints{}} : std::nullopt;
    }
    if (!private_file(fd.get())) {
        return std::nullopt;
    }
    std::string bytes;
    std::array<char, 4096> buffer{};
    for (;;) {
        const auto count = ::read(fd.get(), buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0) {
            return std::nullopt;
        }
        if (count == 0) {
            break;
        }
        bytes.append(buffer.data(), static_cast<std::size_t>(count));
        if (bytes.size() > config::kMaxConfigBytes) {
            return std::nullopt;
        }
    }
    try {
        const auto document = json::parse(bytes);
        if (!document.is_object() || document.at("version") != 1 ||
            !document.at("user_id").is_number_integer() || !document.at("rules").is_object()) {
            return std::nullopt;
        }
        Checkpoints result;
        result.user = document.at("user_id").get<std::int64_t>();
        if (!core::valid_td_message_id(result.user)) {
            return std::nullopt;
        }
        for (const auto& [name, value] : document.at("rules").items()) {
            if (!paths::valid_account_name(name) || !value.at("start").is_number_integer() ||
                !value.at("through").is_number_integer()) {
                return std::nullopt;
            }
            Checkpoint item{
                value.at("start").get<std::int64_t>(), value.at("through").get<std::int64_t>(), {}};
            if (item.start <= 0 || item.through < item.start || item.through > core::kTdInt53Max) {
                return std::nullopt;
            }
            const auto& pending = value.at("pending");
            if (!pending.is_object()) {
                return std::nullopt;
            }
            for (const auto& [key, since] : pending.items()) {
                std::int64_t id = 0;
                const auto parsed = std::from_chars(key.data(), key.data() + key.size(), id);
                if (parsed.ec != std::errc{} || parsed.ptr != key.data() + key.size() ||
                    key != std::to_string(id) || !core::valid_td_chat_id(id) ||
                    !since.is_number_integer()) {
                    return std::nullopt;
                }
                const auto date = since.get<std::int64_t>();
                if (date < item.start || date > core::kTdInt53Max) {
                    return std::nullopt;
                }
                item.pending.emplace(id, date);
            }
            result.rules.emplace(name, std::move(item));
        }
        return result;
    } catch (const json::exception&) {
        return std::nullopt;
    }
}

bool store_checkpoints(const std::string& directory, const Checkpoints& state) {
    json rules = json::object();
    for (const auto& [name, item] : state.rules) {
        json pending = json::object();
        for (const auto& [id, since] : item.pending) {
            pending[std::to_string(id)] = since;
        }
        rules[name] = {{"start", item.start}, {"through", item.through}, {"pending", pending}};
    }
    const auto bytes = json{{"version", 1}, {"user_id", state.user}, {"rules", rules}}.dump();
    if (bytes.size() > config::kMaxConfigBytes) {
        return false;
    }
    const auto parent = open_state_directory(directory);
    if (!parent) {
        return false;
    }
    const Descriptor stale(
        ::openat(parent.get(), kTempName.data(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (stale) {
        if (!private_file(stale.get()) || ::unlinkat(parent.get(), kTempName.data(), 0) != 0) {
            return false;
        }
    } else if (errno != ENOENT) {
        return false;
    }
    const Descriptor file(::openat(parent.get(), kTempName.data(),
                                   O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
    if (!file) {
        return false;
    }
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto count = ::write(file.get(), bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        offset += static_cast<std::size_t>(count);
    }
    return ::fsync(file.get()) == 0 &&
           ::renameat(parent.get(), kTempName.data(), parent.get(), kStateName.data()) == 0 &&
           ::fsync(parent.get()) == 0;
}

std::string_view chat_type(core::TdChatKind kind) {
    switch (kind) {
    case core::TdChatKind::Private:
        return "private";
    case core::TdChatKind::BasicGroup:
        return "basic_group";
    case core::TdChatKind::Supergroup:
        return "supergroup";
    case core::TdChatKind::Channel:
        return "channel";
    default:
        return "";
    }
}

template <typename Items, typename Value> bool contains(const Items& items, const Value& value) {
    return std::ranges::find(items, value) != items.end();
}

bool direction_matches(const AutoDownloadRule& rule, bool outgoing) {
    return rule.direction == "any" ||
           (outgoing ? rule.direction == "outgoing" : rule.direction == "incoming");
}

bool possibly_matches(const AutoDownloadRule& rule, std::int64_t chat) {
    return !contains(rule.exclude_chat_ids, chat) &&
           (contains(rule.chat_ids, chat) || !rule.chat_types.empty() || !rule.folder_ids.empty());
}

bool extension_matches(const AutoDownloadRule& rule, const std::string& name) {
    if (rule.extensions.empty()) {
        return true;
    }
    auto suffix = std::filesystem::path(name).extension().string();
    if (suffix.size() <= 1) {
        return false;
    }
    suffix.erase(0, 1);
    for (auto& ch : suffix) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return contains(rule.extensions, suffix);
}

bool size_matches(const AutoDownloadRule& rule, std::int64_t bytes) {
    return bytes > 0 && bytes >= rule.min_bytes && bytes <= rule.max_bytes;
}

bool has_space(const std::string& directory, std::uint64_t required, std::uint64_t reserve) {
    struct statvfs stats {};
    if (::statvfs(directory.c_str(), &stats) != 0 || stats.f_frsize == 0) {
        return false;
    }
    const auto bytes = required + reserve;
    const auto blocks = bytes / stats.f_frsize + (bytes % stats.f_frsize != 0 ? 1U : 0U);
    return stats.f_bavail >= blocks;
}

bool same_device(const std::string& first, const std::string& second) {
    struct stat a {
    }, b{};
    return ::stat(first.c_str(), &a) == 0 && ::stat(second.c_str(), &b) == 0 &&
           a.st_dev == b.st_dev;
}

bool within_directory(std::string_view child, const std::string& parent) {
    return child == parent || child.starts_with(parent + "/");
}

std::int64_t lower_bound(const Checkpoint& value, std::int64_t chat) {
    const auto normal = std::max(value.start, value.through - kOverlapSeconds);
    const auto pending = value.pending.find(chat);
    return pending == value.pending.end() ? normal : std::min(normal, pending->second);
}

void retain_pending(Checkpoint& checkpoint, std::int64_t chat, std::int64_t date) {
    date = std::max(checkpoint.start, date);
    auto [existing, inserted] = checkpoint.pending.emplace(chat, date);
    if (!inserted) {
        existing->second = std::min(existing->second, date);
    }
}

bool not_found(const core::TdValue& value) {
    const auto* error = value.get_if<core::TdError>();
    return error &&
           (error->code == 404 || (error->code == 400 && error->message == "Message not found"));
}

} // namespace

bool auto_download_chat_matches(const AutoDownloadRule& rule, const core::TdChat& chat) {
    const auto kind = chat_type(chat.kind);
    if (kind.empty() || contains(rule.exclude_chat_ids, chat.id)) {
        return false;
    }
    if (contains(rule.chat_ids, chat.id) || contains(rule.chat_types, kind)) {
        return true;
    }
    const auto folder_matches = [&](const core::TdChatList& list) {
        return list.kind == core::TdChatListKind::Folder &&
               contains(rule.folder_ids, list.folder_id);
    };
    return std::ranges::any_of(chat.chat_lists, folder_matches) ||
           std::ranges::any_of(chat.positions, [&](const auto& pos) {
               return pos.order != 0 && folder_matches(pos.list);
           });
}

class AutoDownloadService::Impl {
  public:
    Impl(core::TdClient& client, ConfigRuntime& config, std::string account, std::string data_dir,
         std::string state_dir)
        : client_(client), config_(config), account_(std::move(account)),
          data_dir_(std::move(data_dir)), state_dir_(std::move(state_dir)) {
        subscription_ =
            client_.subscribe_updates([this](const TdValue& value) { on_update(value); });
        try {
            worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
        } catch (...) {
            client_.unsubscribe_updates(subscription_);
            throw;
        }
    }
    ~Impl() {
        stop();
    }
    void stop() {
        const std::lock_guard stopping(stop_mutex_);
        if (!worker_.joinable()) {
            return;
        }
        enabled_.store(false);
        client_.unsubscribe_updates(subscription_);
        worker_.request_stop();
        wake_.notify_all();
        worker_.join();
    }

  private:
    void on_update(const TdValue& value) {
        if (!enabled_.load()) {
            return;
        }
        const core::TdMessageSummary* message = nullptr;
        if (const auto* update = value.get_if<core::TdUpdateNewMessage>()) {
            message = &update->message;
        } else if (const auto* sent = value.get_if<core::TdUpdateMessageSendSucceeded>();
                   sent && sent->message) {
            message = &sent->message->message;
        }
        if (!message || message->content_kind == core::TdMessageContentKind::Text ||
            !core::valid_td_message_id(message->id) || !core::valid_td_chat_id(message->chat_id)) {
            return;
        }
        const auto auth = client_.auth_state();
        if (!auth || auth->data.state != core::AuthState::Ready) {
            return;
        }
        const std::lock_guard lock(queue_mutex_);
        if (queue_size_ == queue_.size()) {
            return;
        } // The periodic reconciliation covers overflow.
        queue_[(queue_head_ + queue_size_) % queue_.size()] = {message->chat_id, message->id,
                                                               message->date, message->is_outgoing,
                                                               auth->client_generation};
        ++queue_size_;
        wake_.notify_one();
    }

    std::optional<Locator> pop() {
        const std::lock_guard lock(queue_mutex_);
        if (queue_size_ == 0) {
            return std::nullopt;
        }
        auto item = queue_[queue_head_];
        queue_head_ = (queue_head_ + 1) % queue_.size();
        --queue_size_;
        return item;
    }

    bool authorized() const {
        if (stop_.stop_requested()) {
            return false;
        }
        const auto current = client_.auth_state();
        const auto settings = config_.current(account_);
        return current && auth_ && current->data.state == core::AuthState::Ready &&
               current->client_generation == auth_->client_generation &&
               current->auth_sequence == auth_->auth_sequence &&
               settings.state == ConfigAdmissionState::Ready &&
               settings.generation == config_generation_;
    }

    bool active() const {
        return authorized() && Clock::now() >= retry_at_;
    }

    void observe_error(const TdValue& result) {
        if (const auto* error = result.get_if<core::TdError>(); error && error->code == 429) {
            const auto delay = std::chrono::seconds(parse_retry_after_seconds(error->message));
            retry_at_ = Clock::now() + std::max(300s, delay);
        }
    }

    template <typename Start> std::optional<TdValue> query(Start start) {
        if (!active()) {
            return std::nullopt;
        }
        try {
            auto response = start(auth_);
            const auto deadline = Clock::now() + 30s;
            while (response.wait_for(100ms) != std::future_status::ready) {
                if (!active() || Clock::now() >= deadline) {
                    return std::nullopt;
                }
            }
            if (!active()) {
                return std::nullopt;
            }
            auto result = response.get();
            observe_error(result);
            return result;
        } catch (const std::exception&) {
            // TDLib requests can fail on shutdown or authorization replacement.
            return std::nullopt;
        }
    }

    struct InFlightDownload {
        std::int32_t file_id;
        std::uint64_t generation;
        std::future<TdValue> response;
    };

    std::optional<core::TdFile> download(const core::TdFile& file) {
        if (!active()) {
            return std::nullopt;
        }
        // A synchronous TDLib request keeps downloading even if the caller
        // stops waiting. Retain the slot until its terminal response arrives.
        if (in_flight_) {
            if (in_flight_->response.wait_for(0s) != std::future_status::ready) {
                return std::nullopt;
            }
            auto prior = std::move(*in_flight_);
            in_flight_.reset();
            try {
                auto result = prior.response.get();
                if (prior.generation == auth_->client_generation) {
                    observe_error(result);
                    if (prior.file_id == file.id) {
                        if (const auto* completed = result.get_if<core::TdFile>()) {
                            return *completed;
                        }
                    }
                }
            } catch (const std::exception&) {
                // A failed terminal response releases the slot for a retry.
            }
        }
        if (!active()) {
            return std::nullopt;
        }
        if (file.local && file.local->is_downloading_completed) {
            return file;
        }
        try {
            in_flight_.emplace(InFlightDownload{file.id, auth_->client_generation,
                                                client_.download_file(auth_, file.id, true)});
            const auto deadline = Clock::now() + 5min;
            while (in_flight_->response.wait_for(100ms) != std::future_status::ready) {
                if (!active() || Clock::now() >= deadline) {
                    return std::nullopt;
                }
            }
            auto finished = std::move(*in_flight_);
            in_flight_.reset();
            auto result = finished.response.get();
            if (active()) {
                observe_error(result);
                if (const auto* completed = result.get_if<core::TdFile>()) {
                    return *completed;
                }
            }
        } catch (const std::exception&) {
            // TDLib can close the generation while the download is waiting.
        }
        return std::nullopt;
    }

    std::optional<std::int64_t> server_time() {
        const auto response = query([&](const auto& auth) { return client_.get_unix_time(auth); });
        const auto* value = response ? response->get_if<core::TdOptionInteger>() : nullptr;
        if (!value || value->value <= 0 || value->value > core::kTdInt53Max) {
            return std::nullopt;
        }
        return value->value;
    }

    bool refresh() {
        const auto settings = config_.current(account_);
        const auto auth = client_.auth_state();
        if (!auth || auth->data.state != core::AuthState::Ready ||
            settings.state != ConfigAdmissionState::Ready) {
            enabled_.store(false);
            initialized_ = false;
            return false;
        }
        if (initialized_ && auth_ && auth->client_generation == auth_->client_generation &&
            auth->auth_sequence == auth_->auth_sequence &&
            settings.generation == config_generation_) {
            return !rules_.empty();
        }
        enabled_.store(false);
        initialized_ = false;
        const auto admitted = config_.admit(account_, RequestDeadline{Clock::now() + 2s});
        if (!admitted.decision) {
            return false;
        }
        const auto* config =
            std::get_if<std::shared_ptr<const AdmittedAccountConfig>>(&*admitted.decision);
        if (!config || !*config || (*config)->state != ConfigAdmissionState::Ready) {
            return false;
        }
        config_generation_ = (*config)->generation;
        auth_ = auth;
        rules_ = (*config)->account_snapshot->accounts.at(account_).auto_download;
        if (rules_.empty()) {
            // A disabled rule must not later resume from its old checkpoint.
            if (auto state = load_checkpoints(state_dir_);
                state && state->user != 0 && !state->rules.empty()) {
                state->rules.clear();
                if (!store_checkpoints(state_dir_, *state)) {
                    return false;
                }
            }
            initialized_ = true;
            return false;
        }
        const auto principal = query([&](const auto& current) { return client_.get_me(current); });
        const auto* me = principal ? principal->get_if<core::TdUserSummary>() : nullptr;
        const auto time = server_time();
        if (!me || !core::valid_td_message_id(me->id) || me->is_bot || !time) {
            return false;
        }
        auto previous = load_checkpoints(state_dir_);
        if (!previous) {
            diagnostic("cannot read checkpoints");
            retry_at_ = Clock::now() + kRetryInterval;
            return false;
        }
        Checkpoints next;
        next.user = me->id;
        for (const auto& rule : rules_) {
            auto old = previous->rules.find(rule.name);
            next.rules.emplace(rule.name, previous->user == me->id && old != previous->rules.end()
                                              ? old->second
                                              : Checkpoint{*time, *time, {}});
        }
        if (!active() || !store_checkpoints(state_dir_, next)) {
            diagnostic("cannot save checkpoints");
            retry_at_ = Clock::now() + kRetryInterval;
            return false;
        }
        checkpoints_ = std::move(next);
        next_sweep_ = Clock::now();
        initialized_ = true;
        enabled_.store(true);
        return true;
    }

    void diagnostic(const char* message) const {
        std::fprintf(stderr, "tgcli auto-download (%s): %s\n", account_.c_str(), message);
    }

    bool list_chats(std::set<std::int64_t>& ids, core::TdChatList list) {
        bool exhausted = false;
        std::int32_t limit = 100;
        while (active()) {
            auto response =
                query([&](const auto& auth) { return client_.get_chats(auth, list, limit); });
            const auto* chats = response ? response->get_if<core::TdChats>() : nullptr;
            if (!chats) {
                return false;
            }
            for (auto id : chats->chat_ids) {
                if (!core::valid_td_chat_id(id)) {
                    return false;
                }
                ids.insert(id);
            }
            if (exhausted && chats->chat_ids.size() < static_cast<std::size_t>(limit)) {
                return true;
            }
            if (!exhausted) {
                response =
                    query([&](const auto& auth) { return client_.load_chats(auth, list, 100); });
                if (!response) {
                    return false;
                }
                if (const auto* error = response->get_if<core::TdError>()) {
                    if (error->code != 404) {
                        return false;
                    }
                    exhausted = true;
                } else if (!response->get_if<core::TdOk>()) {
                    return false;
                }
            }
            if (limit > INT32_MAX - 100) {
                return false;
            }
            limit += 100;
        }
        return false;
    }

    std::vector<std::size_t> matching_rules(const core::TdChat& chat) const {
        std::vector<std::size_t> result;
        for (std::size_t i = 0; i < rules_.size(); ++i) {
            if (auto_download_chat_matches(rules_[i], chat)) {
                result.push_back(i);
            }
        }
        return result;
    }

    bool archive_failure(const AutoDownloadRule& rule, std::string_view reason) {
        if (reported_failures_.emplace(rule.name, reason).second) {
            std::fprintf(stderr, "tgcli auto-download (%s, rule %s): %.*s\n", account_.c_str(),
                         rule.name.c_str(), static_cast<int>(reason.size()), reason.data());
        }
        return false;
    }

    bool archive(const AutoDownloadRule& rule, const Locator& message,
                 const DownloadMediaSelection& media) {
        if (!active()) {
            return false;
        }
        const auto& file = media.file;
        if (!size_matches(rule, file.size) ||
            !contains(rule.media_types, download_media_type_name(media.media_type))) {
            return true;
        }
        const auto directory = rule.archive_dir + "/" + std::to_string(checkpoints_.user) + "/" +
                               std::to_string(message.chat) + "/" + std::to_string(message.message);
        // This includes every account root, even if a configured archive
        // ancestor happens to contain an account named after the user ID.
        if (within_directory(directory, std::filesystem::path(data_dir_).parent_path().string()) ||
            within_directory(directory, std::filesystem::path(state_dir_).parent_path().string())) {
            return archive_failure(rule, "archive destination is inside an account root");
        }
        const auto named = query([&](const auto& auth) {
            return client_.get_suggested_file_name(auth, file.id, directory);
        });
        const auto* name = named ? named->get_if<core::TdSuggestedFileName>() : nullptr;
        if (!name || !safe_download_leaf(name->value)) {
            return archive_failure(rule, "TDLib suggested filename unavailable");
        }
        if (!extension_matches(rule, name->value)) {
            return true;
        }
        std::string error;
        if (!paths::ensure_directory_parents(directory + "/", error, true) ||
            !paths::validate_private_dir(directory, ::getuid(), error)) {
            return archive_failure(rule, "cannot create or synchronize private archive directory");
        }
        const auto existing = inspect_download_archive(directory, file.size);
        if (existing != ArchiveFileState::Missing) {
            return existing == ArchiveFileState::Present ||
                   archive_failure(rule,
                                   "existing archive file cannot be verified or synchronized");
        }
        const auto bytes = static_cast<std::uint64_t>(file.size);
        const auto reserve = static_cast<std::uint64_t>(rule.min_free_bytes);
        const bool cached = file.local && file.local->is_downloading_completed;
        const auto files_dir = data_dir_ + "/tdlib/files";
        const bool shared_disk = same_device(files_dir, directory);
        if (!has_space(directory, bytes + (!cached && shared_disk ? bytes : 0), reserve) ||
            (!cached && !shared_disk && !has_space(files_dir, bytes, reserve))) {
            return archive_failure(rule, "insufficient free disk space or inaccessible storage");
        }
        const auto completed = download(file);
        if (!completed) {
            return archive_failure(rule, "TDLib download has not completed");
        }
        DownloadFileTracker tracker(file.id);
        const auto event = tracker.observe(*completed, true);
        if (event.status != DownloadFileEventStatus::Accepted || !event.completed ||
            completed->size != file.size || !has_space(directory, bytes, reserve)) {
            return archive_failure(rule, "completed file failed validation or free-space check");
        }
        auto basename = name->value;
        if (basename.starts_with(".tgcli-download.") && basename.ends_with(".tmp")) {
            basename.insert(0, "file-");
        }
        const auto result = publish_download_file(
            *completed, {directory, basename, false}, [&] { return active(); }, {},
            [&] { return !stop_.stop_requested(); });
        if (std::holds_alternative<PublishedDownload>(result)) {
            ++published_files_;
            published_bytes_ += bytes;
            return true;
        }
        const auto& failure = std::get<DownloadFilesystemError>(result);
        if (failure.kind == DownloadFilesystemErrorKind::OutputExists &&
            inspect_download_archive(directory, file.size) == ArchiveFileState::Present) {
            return true;
        }
        return archive_failure(rule, "could not publish archive file");
    }

    void process(const Locator& message, const std::vector<std::size_t>& candidates,
                 std::vector<bool>& success, bool sweep) {
        std::vector<std::size_t> selected;
        for (auto index : candidates) {
            const auto& rule = rules_[index];
            const auto& checkpoint = checkpoints_.rules.at(rule.name);
            const auto since = sweep ? lower_bound(checkpoint, message.chat) : checkpoint.start;
            if (message.date >= since && direction_matches(rule, message.outgoing)) {
                selected.push_back(index);
            }
        }
        if (selected.empty() || !active()) {
            return;
        }
        const auto response = query([&](const auto& auth) {
            return client_.get_download_message(auth, message.chat, message.message);
        });
        if (response && not_found(*response)) {
            return;
        }
        const auto* downloaded = response ? response->get_if<core::TdDownloadMessage>() : nullptr;
        if (!downloaded || downloaded->id != message.message ||
            downloaded->chat_id != message.chat) {
            for (auto index : selected) {
                success[index] = false;
            }
            return;
        }
        if (!downloaded->archivable) {
            return;
        }
        const auto media = select_download_media(*downloaded, true);
        if (const auto* failure = std::get_if<DownloadMediaError>(&media)) {
            if (*failure == DownloadMediaError::Malformed) {
                for (auto index : selected) {
                    success[index] = false;
                }
            }
            return;
        }
        for (auto index : selected) {
            if (!archive(rules_[index], message, std::get<DownloadMediaSelection>(media))) {
                success[index] = false;
            }
        }
    }

    bool scan_chat(const core::TdChat& chat, const std::vector<std::size_t>& candidates,
                   std::vector<bool>& success) {
        auto since = std::numeric_limits<std::int64_t>::max();
        for (auto index : candidates) {
            since =
                std::min(since, lower_bound(checkpoints_.rules.at(rules_[index].name), chat.id));
        }
        if (chat.last_message && chat.last_message->date < since) {
            return true;
        }
        if (since <= 0 || since > std::numeric_limits<std::int32_t>::max()) {
            return false;
        }
        const auto cutoff_response = query([&](const auto& auth) {
            return client_.get_chat_message_by_date(auth, chat.id,
                                                    static_cast<std::int32_t>(since - 1));
        });
        if (!cutoff_response) {
            return false;
        }
        std::optional<std::int64_t> cutoff;
        if (const auto* previous = cutoff_response->get_if<core::TdMessageSummary>();
            previous && previous->chat_id == chat.id && previous->date > 0 &&
            previous->date < since && core::valid_td_message_id(previous->id)) {
            cutoff = previous->id;
        } else if (const auto* error = cutoff_response->get_if<core::TdError>();
                   !error || error->code != 404) {
            return false;
        }
        std::optional<std::int64_t> anchor;
        while (active()) {
            const auto response = query([&](const auto& auth) {
                return client_.get_chat_history(auth, chat.id, anchor.value_or(0), 0,
                                                kFetchPageLimit, false);
            });
            const auto* page = response ? response->get_if<core::TdMessages>() : nullptr;
            if (!page) {
                return false;
            }
            const auto scan = scan_fetch_page(*page, {chat.id, anchor, cutoff, 0});
            if (scan.error != FetchScanError::None) {
                return false;
            }
            if (!scan.oldest_message_id) {
                return !cutoff && (anchor || !chat.last_message);
            }
            for (const auto& item : page->messages) {
                if (!item || item->id == anchor) {
                    continue;
                }
                if (item->date < since) {
                    continue;
                }
                if (item->content_kind != core::TdMessageContentKind::Text) {
                    process({chat.id, item->id, item->date, item->is_outgoing,
                             auth_->client_generation},
                            candidates, success, true);
                }
            }
            if (scan.since_anchor_observed) {
                return true;
            }
            if (cutoff && *scan.oldest_message_id < *cutoff) {
                return false;
            }
            anchor = scan.oldest_message_id;
        }
        return false;
    }

    bool reconcile() {
        reported_failures_.clear();
        const auto time = server_time();
        if (!time) {
            return false;
        }
        std::set<std::int64_t> ids;
        bool categories = false;
        std::set<std::int32_t> folders;
        for (const auto& rule : rules_) {
            ids.insert(rule.chat_ids.begin(), rule.chat_ids.end());
            for (const auto& [id, since] : checkpoints_.rules.at(rule.name).pending) {
                ids.insert(id);
            }
            categories = categories || !rule.chat_types.empty();
            folders.insert(rule.folder_ids.begin(), rule.folder_ids.end());
        }
        if (categories && (!list_chats(ids, {core::TdChatListKind::Main, 0, 0}) ||
                           !list_chats(ids, {core::TdChatListKind::Archive, 0, 0}))) {
            return false;
        }
        for (auto folder : folders) {
            if (!list_chats(ids, {core::TdChatListKind::Folder, folder, 0})) {
                return false;
            }
        }
        auto next = checkpoints_;
        bool complete = true;
        for (auto id : ids) {
            if (!active()) {
                return false;
            }
            const auto response =
                query([&](const auto& auth) { return client_.get_chat(auth, id); });
            const auto* chat = response ? response->get_if<core::TdChat>() : nullptr;
            if (!chat || chat->id != id) {
                for (const auto& rule : rules_) {
                    auto& checkpoint = next.rules.at(rule.name);
                    if (possibly_matches(rule, id)) {
                        retain_pending(checkpoint, id, lower_bound(checkpoint, id));
                        complete = false;
                    } else {
                        checkpoint.pending.erase(id);
                    }
                }
                continue;
            }
            const auto candidates = matching_rules(*chat);
            std::vector<bool> success(rules_.size(), true);
            if (!candidates.empty() && !scan_chat(*chat, candidates, success)) {
                for (auto index : candidates) {
                    success[index] = false;
                }
            }
            for (std::size_t i = 0; i < rules_.size(); ++i) {
                auto& checkpoint = next.rules.at(rules_[i].name);
                if (success[i]) {
                    checkpoint.pending.erase(id);
                } else {
                    retain_pending(checkpoint, id, lower_bound(checkpoint, id));
                    complete = false;
                }
            }
        }
        if (!active()) {
            return false;
        }
        for (std::size_t i = 0; i < rules_.size(); ++i) {
            auto& checkpoint = next.rules.at(rules_[i].name);
            checkpoint.through = std::max(checkpoint.through, *time);
        }
        if (!store_checkpoints(state_dir_, next)) {
            return false;
        }
        checkpoints_ = std::move(next);
        std::fprintf(
            stderr,
            "tgcli auto-download (%s): archived %llu files (%llu bytes); reconciliation %s\n",
            account_.c_str(), static_cast<unsigned long long>(published_files_),
            static_cast<unsigned long long>(published_bytes_),
            complete ? "finished" : "incomplete");
        published_files_ = 0;
        published_bytes_ = 0;
        return complete;
    }

    void process_live(const Locator& message) {
        if (!auth_ || message.generation != auth_->client_generation) {
            return;
        }
        const auto response =
            query([&](const auto& auth) { return client_.get_chat(auth, message.chat); });
        const auto* chat = response ? response->get_if<core::TdChat>() : nullptr;
        if (!chat || chat->id != message.chat) {
            std::vector<std::size_t> possible;
            for (std::size_t i = 0; i < rules_.size(); ++i) {
                if (possibly_matches(rules_[i], message.chat)) {
                    possible.push_back(i);
                }
            }
            remember_failures(message, possible);
            return;
        }
        const auto candidates = matching_rules(*chat);
        std::vector<std::size_t> late;
        for (auto index : candidates) {
            const auto& checkpoint = checkpoints_.rules.at(rules_[index].name);
            if (message.date < lower_bound(checkpoint, message.chat)) {
                late.push_back(index);
            }
        }
        remember_failures(message, late);
        std::vector<bool> success(rules_.size(), true);
        process(message, candidates, success, false);
        std::vector<std::size_t> failed;
        for (auto index : candidates) {
            if (!success[index]) {
                failed.push_back(index);
            }
        }
        remember_failures(message, failed);
    }

    void remember_failures(const Locator& message, const std::vector<std::size_t>& candidates) {
        if (candidates.empty() || !authorized()) {
            return;
        }
        auto next = checkpoints_;
        bool changed = false;
        for (auto index : candidates) {
            const auto& rule = rules_[index];
            auto& checkpoint = next.rules.at(rule.name);
            if (message.date < checkpoint.start || !direction_matches(rule, message.outgoing)) {
                continue;
            }
            retain_pending(checkpoint, message.chat, message.date);
            changed = true;
        }
        if (changed) {
            checkpoints_ = std::move(next);
            if (store_checkpoints(state_dir_, checkpoints_)) {
                next_sweep_ = std::min(next_sweep_, Clock::now() + kRetryInterval);
            } else {
                diagnostic("cannot save pending chat checkpoints");
                // Keep volatile pending boundaries until they can be made durable.
                dirty_checkpoint_ = true;
                retry_at_ = Clock::now() + kRetryInterval;
            }
        }
    }

    void run(std::stop_token stop) {
        stop_ = stop;
        while (!stop.stop_requested()) {
            try {
                if (dirty_checkpoint_ && Clock::now() >= retry_at_) {
                    dirty_checkpoint_ = !store_checkpoints(state_dir_, checkpoints_);
                    if (dirty_checkpoint_) {
                        retry_at_ = Clock::now() + kRetryInterval;
                    } else {
                        next_sweep_ = Clock::now();
                    }
                }
                if (!dirty_checkpoint_ && Clock::now() >= retry_at_ && refresh()) {
                    if (Clock::now() >= next_sweep_) {
                        const auto complete = reconcile();
                        if (!complete && active()) {
                            diagnostic("reconciliation incomplete; will retry");
                        }
                        next_sweep_ = Clock::now() + (complete ? kSweepInterval : kRetryInterval);
                        continue;
                    }
                    if (auto message = pop()) {
                        process_live(*message);
                        continue;
                    }
                }
            } catch (const std::exception&) {
                diagnostic("background operation failed; will retry");
                initialized_ = false;
                retry_at_ = Clock::now() + kRetryInterval;
            }
            std::unique_lock lock(queue_mutex_);
            wake_.wait_for(lock, 1s);
        }
        enabled_.store(false);
    }

    core::TdClient& client_;
    ConfigRuntime& config_;
    std::string account_, data_dir_, state_dir_;
    std::uint64_t subscription_ = 0;
    std::atomic<bool> enabled_ = false;
    std::mutex queue_mutex_;
    std::mutex stop_mutex_;
    std::condition_variable wake_;
    std::array<Locator, kQueueCapacity> queue_{};
    std::size_t queue_head_ = 0, queue_size_ = 0;
    std::stop_token stop_;
    std::shared_ptr<const core::AuthStateSnapshot> auth_;
    std::uint64_t config_generation_ = 0;
    std::vector<AutoDownloadRule> rules_;
    Checkpoints checkpoints_;
    bool initialized_ = false;
    bool dirty_checkpoint_ = false;
    std::optional<InFlightDownload> in_flight_;
    std::uint64_t published_files_ = 0, published_bytes_ = 0;
    std::set<std::pair<std::string, std::string_view>> reported_failures_;
    Clock::time_point next_sweep_{}, retry_at_{};
    std::jthread worker_;
};

AutoDownloadService::AutoDownloadService(core::TdClient& client, ConfigRuntime& config,
                                         std::string account, std::string data_dir,
                                         std::string state_dir)
    : impl_(std::make_unique<Impl>(client, config, std::move(account), std::move(data_dir),
                                   std::move(state_dir))) {}
AutoDownloadService::~AutoDownloadService() = default;
void AutoDownloadService::stop() {
    impl_->stop();
}

} // namespace tgcli::daemon
