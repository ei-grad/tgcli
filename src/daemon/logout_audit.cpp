#include "daemon/logout_audit.hpp"

#include "daemon/account_audit.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace tgcli::daemon {

namespace {

class FileDescriptor final {
  public:
    explicit FileDescriptor(int value = -1) : value_(value) {}
    ~FileDescriptor() {
        if (value_ >= 0) {
            ::close(value_);
        }
    }
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    FileDescriptor(FileDescriptor&& other) noexcept : value_(std::exchange(other.value_, -1)) {}
    FileDescriptor& operator=(FileDescriptor&& other) noexcept {
        if (this != &other) {
            if (value_ >= 0) {
                ::close(value_);
            }
            value_ = std::exchange(other.value_, -1);
        }
        return *this;
    }
    [[nodiscard]] int get() const {
        return value_;
    }

  private:
    int value_;
};

bool injected(const std::shared_ptr<const testing::LogoutAuditHooks>& hooks,
              LogoutAuditFault fault) {
    return hooks && hooks->should_fail && hooks->should_fail(fault);
}

bool valid_directory(int descriptor, uid_t expected_uid) {
    struct stat metadata {};
    return ::fstat(descriptor, &metadata) == 0 && S_ISDIR(metadata.st_mode) &&
           metadata.st_uid == expected_uid && (metadata.st_mode & 07777) == 0700;
}

bool valid_file(int descriptor, uid_t expected_uid) {
    struct stat metadata {};
    return ::fstat(descriptor, &metadata) == 0 && S_ISREG(metadata.st_mode) &&
           metadata.st_uid == expected_uid && (metadata.st_mode & 07777) == 0600 &&
           metadata.st_nlink == 1;
}

bool valid_named_file(int directory, const char* name, uid_t expected_uid, bool& present) {
    struct stat metadata {};
    if (::fstatat(directory, name, &metadata, AT_SYMLINK_NOFOLLOW) != 0) {
        present = false;
        return errno == ENOENT;
    }
    present = true;
    return S_ISREG(metadata.st_mode) && metadata.st_uid == expected_uid &&
           (metadata.st_mode & 07777) == 0600 && metadata.st_nlink == 1;
}

std::optional<std::string>
read_named_file(int directory, const char* name, uid_t expected_uid,
                const std::shared_ptr<const testing::LogoutAuditHooks>& hooks,
                LogoutAuditFailure& failure);

bool contains_only_legacy_records(std::string_view bytes) {
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto end = bytes.find('\n', offset);
        nlohmann::json record;
        if (end == std::string_view::npos ||
            !parse_mixed_account_audit_record(bytes.substr(offset, end - offset), record) ||
            !record.is_object() || !record.contains("schema_version") ||
            record["schema_version"] != 1) {
            return false;
        }
        offset = end + 1;
    }
    return true;
}

bool can_evict_legacy_segment(int directory, const char* name, uid_t expected_uid, bool present,
                              const std::shared_ptr<const testing::LogoutAuditHooks>& hooks,
                              LogoutAuditFailure& failure) {
    if (!present) {
        return true;
    }
    const auto bytes = read_named_file(directory, name, expected_uid, hooks, failure);
    if (!bytes || !contains_only_legacy_records(*bytes)) {
        failure.reason = "rotate_failed";
        return false;
    }
    return true;
}

bool rotate_if_needed(int directory, uid_t expected_uid, std::size_t incoming_size,
                      bool begin_group,
                      const std::shared_ptr<const testing::LogoutAuditHooks>& hooks,
                      LogoutAuditFailure& failure) {
    const auto rotation_bytes = hooks ? hooks->rotation_bytes : std::size_t{32} * 1024 * 1024;
    struct stat current {};
    if (!begin_group || (::fstatat(directory, "audit.log", &current, AT_SYMLINK_NOFOLLOW) != 0 &&
                         errno == ENOENT)) {
        return true;
    }
    if (!S_ISREG(current.st_mode) || current.st_uid != expected_uid ||
        (current.st_mode & 07777) != 0600 || current.st_nlink != 1) {
        failure.reason = "path_invalid";
        return false;
    }
    if (current.st_size < 0 ||
        static_cast<std::uint64_t>(current.st_size) + incoming_size <= rotation_bytes) {
        return true;
    }
    if (injected(hooks, LogoutAuditFault::Rotate)) {
        failure.reason = "rotate_failed";
        return false;
    }

    constexpr std::array<const char*, 5> names{"audit.log", "audit.log.1", "audit.log.2",
                                               "audit.log.3", "audit.log.4"};
    for (const auto* name : names) {
        bool present = false;
        if (!valid_named_file(directory, name, expected_uid, present)) {
            failure.reason = "path_invalid";
            return false;
        }
    }
    bool oldest_present = false;
    if (!valid_named_file(directory, names.back(), expected_uid, oldest_present)) {
        failure.reason = "path_invalid";
        return false;
    }
    if (!can_evict_legacy_segment(directory, names.back(), expected_uid, oldest_present, hooks,
                                  failure)) {
        return false;
    }
    if (oldest_present && ::unlinkat(directory, names.back(), 0) != 0) {
        failure.reason = "rotate_failed";
        return false;
    }
    for (std::size_t index = names.size() - 1; index > 0; --index) {
        bool present = false;
        if (!valid_named_file(directory, names.at(index - 1), expected_uid, present)) {
            failure.reason = "path_invalid";
            return false;
        }
        if (present &&
            ::renameat(directory, names.at(index - 1), directory, names.at(index)) != 0) {
            failure.reason = "rotate_failed";
            return false;
        }
    }
    if (::fsync(directory) != 0) {
        failure.reason = "rotate_failed";
        return false;
    }
    return true;
}

bool write_all(int descriptor, std::string_view bytes) {
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto count = ::write(descriptor, bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        offset += static_cast<std::size_t>(count);
    }
    return true;
}

bool exact_fields(const nlohmann::json& value, std::initializer_list<std::string_view> fields) {
    if (!value.is_object() || value.size() != fields.size()) {
        return false;
    }
    return std::all_of(fields.begin(), fields.end(), [&value](std::string_view field) {
        return value.contains(std::string(field));
    });
}

bool valid_invocation_id(std::string_view value) {
    return value.size() == 32 && std::all_of(value.begin(), value.end(), [](char character) {
               return (character >= '0' && character <= '9') ||
                      (character >= 'a' && character <= 'f');
           });
}

std::optional<std::string>
read_named_file(int directory, const char* name, uid_t expected_uid,
                const std::shared_ptr<const testing::LogoutAuditHooks>& hooks,
                LogoutAuditFailure& failure) {
    const FileDescriptor file(::openat(directory, name, O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    if (file.get() < 0) {
        if (errno == ENOENT) {
            return std::string{};
        }
        failure.reason = "open_failed";
        return std::nullopt;
    }
    if (!valid_file(file.get(), expected_uid)) {
        failure.reason = "path_invalid";
        return std::nullopt;
    }
    if (injected(hooks, LogoutAuditFault::InspectSync) || ::fsync(file.get()) != 0) {
        failure.reason = "sync_failed";
        return std::nullopt;
    }
    struct stat metadata {};
    constexpr std::uint64_t kReadLimit = account_audit_limits::kLegacySegmentBytes;
    if (::fstat(file.get(), &metadata) != 0 || metadata.st_size < 0 ||
        static_cast<std::uint64_t>(metadata.st_size) > kReadLimit) {
        failure.reason = "path_invalid";
        return std::nullopt;
    }
    std::string bytes(static_cast<std::size_t>(metadata.st_size), '\0');
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto count = ::read(file.get(), bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            failure.reason = "open_failed";
            return std::nullopt;
        }
        offset += static_cast<std::size_t>(count);
    }
    return bytes;
}

struct PendingAudit {
    proto::LogoutPlan plan;
    std::vector<AuditStage> stages;
};

std::optional<AuthoritySource> parse_authority_source(const nlohmann::json& value) {
    if (value == "request") {
        return AuthoritySource::Request;
    }
    if (value == "config") {
        return AuthoritySource::Config;
    }
    return std::nullopt;
}

std::optional<ConfirmationSource> parse_confirmation_source(const nlohmann::json& value) {
    if (value == "yes") {
        return ConfirmationSource::Yes;
    }
    if (value == "tty") {
        return ConfirmationSource::Tty;
    }
    return std::nullopt;
}

using PendingAudits = std::map<std::string, PendingAudit, std::less<>>;

std::string audit_timestamp(const nlohmann::json& record) {
    return record["timestamp"].is_string() ? record["timestamp"].get<std::string>() : std::string{};
}

bool consume_intent(const nlohmann::json& record, std::string_view account,
                    const std::string& invocation, PendingAudits& pending,
                    bool invocation_previously_seen) {
    if (!exact_fields(record, {"schema_version", "phase", "invocation_id", "timestamp", "account",
                               "command", "arguments", "plan", "config_snapshot",
                               "authority_source", "confirmation_source"}) ||
        record["schema_version"] != 1 || record["arguments"] != nlohmann::json::object() ||
        invocation_previously_seen) {
        return false;
    }
    std::string error;
    auto plan = proto::parse_logout_plan(record["plan"], error);
    const auto authority = parse_authority_source(record["authority_source"]);
    const auto confirmation = parse_confirmation_source(record["confirmation_source"]);
    if (!plan || plan->account() != account || !record["config_snapshot"].is_string() ||
        !authority || !confirmation) {
        return false;
    }
    auto canonical = make_logout_audit_intent({invocation, audit_timestamp(record)}, *plan,
                                              record["config_snapshot"].get<std::string>(),
                                              *authority, *confirmation, error);
    if (!canonical || serialize(*canonical) != record) {
        return false;
    }
    pending.emplace(invocation, PendingAudit{std::move(*plan), {AuditStage::IntentSynced}});
    return true;
}

bool consume_checkpoint(const nlohmann::json& record, const std::string& invocation,
                        PendingAudit& pending) {
    if (!exact_fields(record, {"schema_version", "phase", "invocation_id", "timestamp", "account",
                               "command", "stage"}) ||
        record["schema_version"] != 1 || !record["stage"].is_string()) {
        return false;
    }
    const auto stage = parse_audit_stage(record["stage"].get_ref<const std::string&>());
    if (!stage ||
        (*stage != AuditStage::LogoutSendStarted && *stage != AuditStage::LogoutClosedConfirmed)) {
        return false;
    }
    auto candidate = pending.stages;
    candidate.push_back(*stage);
    std::string error;
    if (!validate_audit_stage_prefix(DestructiveCommand::Logout, candidate, error)) {
        return false;
    }
    auto canonical = make_logout_audit_checkpoint({invocation, audit_timestamp(record)},
                                                  pending.plan, *stage, error);
    if (!canonical || serialize(*canonical) != record) {
        return false;
    }
    pending.stages = std::move(candidate);
    return true;
}

bool valid_outcome_shape(const nlohmann::json& record, std::size_t stage_count) {
    return exact_fields(record, {"schema_version", "phase", "invocation_id", "timestamp", "account",
                                 "command", "success", "mutation_state", "completed_stages",
                                 "result", "error"}) &&
           record["schema_version"] == 1 && record["success"].is_boolean() &&
           record["mutation_state"].is_string() && record["completed_stages"].is_array() &&
           record["completed_stages"].size() == stage_count;
}

bool completed_stages_match(const nlohmann::json& record, const std::vector<AuditStage>& expected) {
    for (std::size_t index = 0; index < expected.size(); ++index) {
        const auto& stage = record["completed_stages"].at(index);
        if (!stage.is_string() || stage != audit_stage_name(expected.at(index))) {
            return false;
        }
    }
    return true;
}

bool consume_outcome(const nlohmann::json& record, const std::string& invocation,
                     const PendingAudit& pending) {
    if (!valid_outcome_shape(record, pending.stages.size()) ||
        !completed_stages_match(record, pending.stages)) {
        return false;
    }
    std::string error;
    const AuditRecordIdentity identity{invocation, audit_timestamp(record)};
    std::optional<AuditOutcome> canonical;
    if (record["success"].get<bool>()) {
        if (!record["error"].is_null()) {
            return false;
        }
        canonical =
            make_logout_success_audit_outcome(identity, pending.plan, pending.stages, error);
    } else {
        if (!record["result"].is_null()) {
            return false;
        }
        auto outcome_error = parse_structured_outcome_error(record["error"], error);
        if (!outcome_error) {
            return false;
        }
        canonical = make_failure_audit_outcome(identity, proto::DestructivePlan{pending.plan},
                                               pending.stages, *outcome_error, error);
    }
    return canonical && serialize(*canonical) == record;
}

bool consume_audit_line(const nlohmann::json& record, std::string_view account,
                        PendingAudits& pending, bool invocation_previously_seen) {
    if (!record.is_object() || !record.contains("phase") || !record["phase"].is_string() ||
        !record.contains("invocation_id") || !record["invocation_id"].is_string() ||
        !valid_invocation_id(record["invocation_id"].get_ref<const std::string&>()) ||
        !record.contains("account") || !record["account"].is_string() ||
        record["account"] != account || !record.contains("command") ||
        record["command"] != "logout") {
        return false;
    }
    const auto& invocation = record["invocation_id"].get_ref<const std::string&>();
    const auto& phase = record["phase"].get_ref<const std::string&>();
    if (phase == "intent") {
        return consume_intent(record, account, invocation, pending, invocation_previously_seen);
    }
    const auto found = pending.find(invocation);
    if (found == pending.end()) {
        return false;
    }
    if (phase == "checkpoint") {
        return consume_checkpoint(record, invocation, found->second);
    }
    if (phase != "outcome" || !consume_outcome(record, invocation, found->second)) {
        return false;
    }
    pending.erase(found);
    return true;
}

std::optional<IncompleteLogoutAudit> take_first_incomplete(PendingAudits& pending) {
    if (pending.empty()) {
        return std::nullopt;
    }
    auto first = pending.begin();
    return IncompleteLogoutAudit{first->first, std::move(first->second.plan),
                                 std::move(first->second.stages)};
}

} // namespace

struct LogoutAuditRecordAdapter::Impl {
    explicit Impl(std::string account_value) : account(std::move(account_value)) {}

    std::string account;
    PendingAudits pending;
};

LogoutAuditRecordAdapter::LogoutAuditRecordAdapter(std::string account)
    : impl_(std::make_unique<Impl>(std::move(account))) {}
LogoutAuditRecordAdapter::~LogoutAuditRecordAdapter() = default;
LogoutAuditRecordAdapter::LogoutAuditRecordAdapter(LogoutAuditRecordAdapter&&) noexcept = default;
LogoutAuditRecordAdapter&
LogoutAuditRecordAdapter::operator=(LogoutAuditRecordAdapter&&) noexcept = default;

bool LogoutAuditRecordAdapter::consume(const nlohmann::json& record,
                                       bool invocation_previously_seen,
                                       LogoutAuditFailure& failure) {
    if (!consume_audit_line(record, impl_->account, impl_->pending, invocation_previously_seen)) {
        failure.reason = "path_invalid";
        return false;
    }
    failure.reason.clear();
    return true;
}

LogoutAuditInspection LogoutAuditRecordAdapter::finish() {
    if (impl_->pending.empty()) {
        return {};
    }
    return {LogoutAuditInspectionStatus::Incomplete, take_first_incomplete(impl_->pending), {}};
}

bool LogoutAuditRecordAdapter::has_incomplete() const {
    return !impl_->pending.empty();
}

LogoutAuditLog::LogoutAuditLog(std::string state_directory, std::string account, uid_t expected_uid,
                               std::shared_ptr<const testing::LogoutAuditHooks> hooks)
    : state_directory_(std::move(state_directory)), account_(std::move(account)),
      expected_uid_(expected_uid), hooks_(std::move(hooks)) {
    audit_path_ = state_directory_ + "/audit.log";
}

const std::string& LogoutAuditLog::path() const {
    return audit_path_;
}

bool LogoutAuditLog::append(const nlohmann::json& record, LogoutAuditFailure& failure,
                            bool begin_group,
                            const LogoutAuditDurableObserver& durable_observer) const {
    const auto slash = path().rfind('/');
    if (slash == std::string::npos || path().substr(0, slash) != state_directory_) {
        failure.reason = "path_invalid";
        return false;
    }
    if (injected(hooks_, LogoutAuditFault::Open)) {
        failure.reason = "open_failed";
        return false;
    }

    const FileDescriptor directory(
        ::open(state_directory_.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW));
    if (directory.get() < 0 || !valid_directory(directory.get(), expected_uid_)) {
        failure.reason = "path_invalid";
        return false;
    }

    const std::string line = record.dump() + '\n';
    if (!rotate_if_needed(directory.get(), expected_uid_, line.size(), begin_group, hooks_,
                          failure)) {
        return false;
    }

    const FileDescriptor file(::openat(directory.get(), "audit.log",
                                       O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW,
                                       0600));
    if (file.get() < 0) {
        failure.reason = "open_failed";
        return false;
    }
    if (::flock(file.get(), LOCK_EX) != 0 || !valid_file(file.get(), expected_uid_)) {
        failure.reason = "path_invalid";
        return false;
    }

    if (injected(hooks_, LogoutAuditFault::Write) || !write_all(file.get(), line)) {
        failure.reason = "write_failed";
        return false;
    }
    if (injected(hooks_, LogoutAuditFault::Sync) || ::fsync(file.get()) != 0 ||
        ::fsync(directory.get()) != 0) {
        failure.reason = "sync_failed";
        return false;
    }
    if (durable_observer) {
        durable_observer();
    }
    if (hooks_ && hooks_->after_sync) {
        hooks_->after_sync(record.value("phase", std::string{}));
    }
    failure.reason.clear();
    return true;
}

// NOLINTNEXTLINE(readability-function-cognitive-complexity): byte-exact legacy parser parity.
LogoutAuditInspection LogoutAuditLog::inspect() const {
    LogoutAuditFailure failure;
    const FileDescriptor directory(
        ::open(state_directory_.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW));
    if (directory.get() < 0 && errno == ENOENT) {
        return {};
    }
    if (directory.get() < 0 || !valid_directory(directory.get(), expected_uid_)) {
        failure.reason = "path_invalid";
        return {LogoutAuditInspectionStatus::Invalid, std::nullopt, std::move(failure)};
    }
    if (injected(hooks_, LogoutAuditFault::InspectSync) || ::fsync(directory.get()) != 0) {
        failure.reason = "sync_failed";
        return {LogoutAuditInspectionStatus::Invalid, std::nullopt, std::move(failure)};
    }

    constexpr std::array<const char*, 5> names{"audit.log.4", "audit.log.3", "audit.log.2",
                                               "audit.log.1", "audit.log"};
    MixedAccountAuditRecordAdapter adapter(account_);
    std::set<std::string, std::less<>> seen_invocations;
    const auto invalid = [&] {
        return LogoutAuditInspection{LogoutAuditInspectionStatus::Invalid,
                                     adapter.finish().incomplete, failure};
    };
    for (const auto* name : names) {
        const FileDescriptor file(::openat(directory.get(), name, O_RDWR | O_CLOEXEC | O_NOFOLLOW));
        if (file.get() < 0 && errno == ENOENT) {
            continue;
        }
        struct stat metadata {};
        if (file.get() < 0 || !valid_file(file.get(), expected_uid_) ||
            ::fstat(file.get(), &metadata) != 0 || metadata.st_size < 0 ||
            static_cast<std::uint64_t>(metadata.st_size) >
                account_audit_limits::kMaximumSegmentBytes) {
            failure.reason = "path_invalid";
            return invalid();
        }
        if (injected(hooks_, LogoutAuditFault::InspectSync) || ::fsync(file.get()) != 0) {
            failure.reason = "sync_failed";
            return invalid();
        }
        std::array<char, account_audit_limits::kIoChunkBytes> chunk{};
        std::string line;
        bool has_v2 = false;
        for (;;) {
            const auto count = ::read(file.get(), chunk.data(), chunk.size());
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count < 0) {
                failure.reason = "open_failed";
                return invalid();
            }
            if (count == 0) {
                break;
            }
            for (std::size_t index = 0; index < static_cast<std::size_t>(count); ++index) {
                const auto byte = chunk.at(index);
                if (byte != '\n') {
                    if (line.size() == account_audit_limits::kIntentJsonBytes) {
                        failure.reason = "path_invalid";
                        return invalid();
                    }
                    line.push_back(byte);
                    continue;
                }
                nlohmann::json parsed;
                const bool parsed_ok = parse_mixed_account_audit_record(line, parsed);
                const auto invocation = parsed.is_object() && parsed.contains("invocation_id") &&
                                                parsed["invocation_id"].is_string()
                                            ? parsed["invocation_id"].get<std::string>()
                                            : std::string{};
                const bool previously_seen = seen_invocations.contains(invocation);
                if (!parsed_ok || !adapter.consume(parsed, previously_seen, failure,
                                                   static_cast<std::uint64_t>(metadata.st_ino))) {
                    failure.reason = "path_invalid";
                    return invalid();
                }
                has_v2 = has_v2 || parsed["schema_version"] == 2;
                if (parsed["phase"] == "intent") {
                    seen_invocations.emplace(invocation);
                }
                line.clear();
            }
        }
        struct stat final_metadata {};
        struct stat named_metadata {};
        if (!line.empty() ||
            (!has_v2 && static_cast<std::uint64_t>(metadata.st_size) >
                            account_audit_limits::kLegacySegmentBytes) ||
            ::fstat(file.get(), &final_metadata) != 0 ||
            ::fstatat(directory.get(), name, &named_metadata, AT_SYMLINK_NOFOLLOW) != 0 ||
            final_metadata.st_dev != metadata.st_dev || final_metadata.st_ino != metadata.st_ino ||
            final_metadata.st_size != metadata.st_size ||
            named_metadata.st_dev != metadata.st_dev || named_metadata.st_ino != metadata.st_ino ||
            named_metadata.st_size != metadata.st_size) {
            failure.reason = "path_invalid";
            return invalid();
        }
    }
    return adapter.finish();
}

LogoutAuditReconcileResult
reconcile_definite_logout_audit(const LogoutAuditLog& audit,
                                const std::function<std::string()>& timestamp,
                                const LogoutAuditInspectionObserver& inspection_observer) {
    for (;;) {
        auto inspection = audit.inspect();
        if (inspection_observer) {
            inspection_observer(inspection);
        }
        if (inspection.status == LogoutAuditInspectionStatus::Clean) {
            return {};
        }
        if (inspection.status == LogoutAuditInspectionStatus::Invalid || !inspection.incomplete) {
            return {LogoutAuditReconcileStatus::Invalid, std::move(inspection.incomplete),
                    std::move(inspection.failure)};
        }

        auto incomplete = std::move(*inspection.incomplete);
        if (incomplete.completed_stages.size() > 1 &&
            incomplete.completed_stages.back() != AuditStage::LogoutClosedConfirmed) {
            return {LogoutAuditReconcileStatus::ObservationRequired, std::move(incomplete), {}};
        }

        const AuditRecordIdentity identity{incomplete.invocation_id, timestamp()};
        std::string error;
        std::optional<AuditOutcome> outcome;
        if (incomplete.completed_stages.size() == 1) {
            auto structured = parse_structured_outcome_error(
                {{"code", "INTERNAL"},
                 {"details", {{"operation", "logout"}, {"reason", "internal_error"}}}},
                error);
            if (structured) {
                outcome =
                    make_failure_audit_outcome(identity, proto::DestructivePlan{incomplete.plan},
                                               incomplete.completed_stages, *structured, error);
            }
        } else {
            outcome = make_logout_success_audit_outcome(identity, incomplete.plan,
                                                        incomplete.completed_stages, error);
        }

        LogoutAuditFailure failure;
        if (!outcome || !audit.append(serialize(*outcome), failure, false, [inspection_observer] {
                if (inspection_observer) {
                    inspection_observer(LogoutAuditInspection{});
                }
            })) {
            return {LogoutAuditReconcileStatus::AppendFailed, std::move(incomplete),
                    std::move(failure)};
        }
    }
}

} // namespace tgcli::daemon
