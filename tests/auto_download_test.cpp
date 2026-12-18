#include "common/config.hpp"
#include "core/td_client.hpp"
#include "daemon/auto_download.hpp"
#include "daemon/config_runtime.hpp"
#include "support/scripted_td_runtime.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

using namespace std::chrono_literals;
using namespace tgcli;
using namespace tgcli::core;
using namespace tgcli::daemon;

namespace {
class Fixture {
  public:
    Fixture() {
        std::string pattern =
            (std::filesystem::temp_directory_path() / "tgcli-auto-test-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()) != nullptr);
        root = pattern;
        std::filesystem::create_directories(data_dir() / "tdlib/files");
        std::filesystem::create_directories(state_dir());
        REQUIRE(::chmod(state_dir().c_str(), 0700) == 0);
        write(data_dir() / "tdlib/files/file.pdf", "hello");
        write_config();
    }
    ~Fixture() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
    void write_config(std::string extra = {}) const {
        write(root / "config.toml",
              "[accounts.main]\n"
              "[[accounts.main.auto_download]]\n"
              "name = \"receipts\"\narchive_dir = \"" +
                  (root / "archive").string() +
                  "\"\nchat_ids = [-1001]\nmedia_types = [\"document\"]\n"
                  "extensions = [\"pdf\"]\nmax_bytes = 5\nmin_free_bytes = 0\n"
                  "direction = \"incoming\"\n" +
                  extra);
    }
    static void write(const std::filesystem::path& filename, const std::string& value) {
        std::ofstream output(filename, std::ios::binary | std::ios::trunc);
        output << value;
        output.close();
        REQUIRE(output.good());
        REQUIRE(::chmod(filename.c_str(), 0600) == 0);
    }
    std::filesystem::path data_dir() const {
        return root / "data/accounts/main";
    }
    std::filesystem::path state_dir() const {
        return root / "state/accounts/main";
    }
    std::filesystem::path root;
};

TdMessageSummary message(std::int64_t id, std::int32_t date, bool outgoing = false) {
    TdMessageSummary m;
    m.id = id;
    m.chat_id = -1001;
    m.date = date;
    m.sender = {.kind = TdMessageSenderKind::User, .id = 42, .tdlib_type_id = 1};
    m.content_kind = TdMessageContentKind::Document;
    m.is_outgoing = outgoing;
    return m;
}
TdChat chat(TdMessageSummary latest) {
    TdChat c;
    c.id = -1001;
    c.kind = TdChatKind::BasicGroup;
    c.last_message = std::move(latest);
    return c;
}
TdDownloadMessage media(std::int64_t id, std::int64_t bytes = 5, bool archivable = true) {
    TdDownloadMessage m;
    m.id = id;
    m.chat_id = -1001;
    m.media_kind = TdDownloadMediaKind::Document;
    m.primary_file = TdFile{.id = static_cast<std::int32_t>(id),
                            .size = bytes,
                            .expected_size = bytes,
                            .local = std::nullopt};
    m.archivable = archivable;
    return m;
}

class Session {
  public:
    explicit Session(const Fixture& fixture)
        : fixture_(fixture), config_((fixture.root / "config.toml").string()) {
        auto runtime = std::make_unique<test::ScriptedTdRuntime>();
        runtime_ = runtime.get();
        client_ = std::make_unique<TdClient>(std::move(runtime));
        REQUIRE(runtime_->wait_for_sent(1));
        client_id_ = runtime_->clients().front();
        runtime_->push_response(client_id_, 1, {}, AuthStateData{AuthState::Ready});
        REQUIRE(eventually([&] { return client_->auth_state()->data.state == AuthState::Ready; }));
    }
    void start(std::int64_t now, TdMessageSummary latest) {
        worker_ = std::make_unique<AutoDownloadService>(
            *client_, config_, "main", fixture_.data_dir().string(), fixture_.state_dir().string());
        respond_reconcile_start(now, std::move(latest));
    }
    void respond_reconcile_start(std::int64_t now, TdMessageSummary latest) {
        TdUserSummary me;
        me.id = 42;
        respond(TdFunctionKind::GetMe, me);
        respond(TdFunctionKind::GetOption, TdOptionInteger{now});
        respond(TdFunctionKind::GetOption, TdOptionInteger{now});
        respond(TdFunctionKind::GetChat, chat(std::move(latest)));
    }
    void stop() {
        worker_.reset();
    }
    void live(TdMessageSummary newest) {
        runtime_->push_update(client_id_, TdValue::from(TdUpdateNewMessage{newest}));
        respond(TdFunctionKind::GetChat, chat(newest));
    }
    template <typename T> TdFunctionData respond(TdFunctionKind expected, T value) {
        const auto next = receive_request(expected);
        runtime_->push_response(client_id_, next.query_id, TdValue::from(std::move(value)));
        return next.function;
    }
    test::SentTdFunction receive_request(TdFunctionKind expected) {
        REQUIRE(runtime_->wait_for_sent(sent_count_ + 1, 5s));
        const auto sent = runtime_->sent_functions();
        REQUIRE(sent.size() == sent_count_ + 1);
        const auto next = sent.back();
        REQUIRE(next.function.kind() == expected);
        ++sent_count_;
        return next;
    }
    void finish_request(const test::SentTdFunction& request, TdValue response) {
        runtime_->push_response(client_id_, request.query_id, std::move(response));
    }
    void complete(std::int64_t id) {
        respond(TdFunctionKind::GetDownloadMessage, media(id));
        respond(TdFunctionKind::GetSuggestedFileName, TdSuggestedFileName{"file.PDF"});
        TdFile completed{
            .id = static_cast<std::int32_t>(id),
            .size = 5,
            .expected_size = 5,
            .local = TdLocalFile{.path = (fixture_.data_dir() / "tdlib/files/file.pdf").string(),
                                 .can_be_downloaded = true,
                                 .is_downloading_active = false,
                                 .is_downloading_completed = true,
                                 .downloaded_size = 5}};
        const auto request = respond(TdFunctionKind::DownloadFile, completed);
        CHECK(std::ranges::find(request.fields(), TdFunctionField{"synchronous", true}) !=
              request.fields().end());
        const auto output = fixture_.root / "archive/42/-1001" / std::to_string(id) / "file.PDF";
        REQUIRE(eventually([&] { return std::filesystem::exists(output); }));
        std::ifstream input(output);
        std::string bytes;
        input >> bytes;
        CHECK(bytes == "hello");
    }
    bool checkpoint_is(std::int64_t through) const {
        std::ifstream input(fixture_.state_dir() / "auto-download.json");
        try {
            return nlohmann::json::parse(input).at("rules").at("receipts").at("through") == through;
        } catch (const nlohmann::json::exception&) {
            return false;
        }
    }
    bool pending_chat() const {
        std::ifstream input(fixture_.state_dir() / "auto-download.json");
        try {
            return nlohmann::json::parse(input)
                .at("rules")
                .at("receipts")
                .at("pending")
                .contains("-1001");
        } catch (const nlohmann::json::exception&) {
            return false;
        }
    }
    template <typename Predicate> static bool eventually(Predicate predicate) {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (std::chrono::steady_clock::now() < deadline) {
            if (predicate()) {
                return true;
            }
            std::this_thread::sleep_for(10ms);
        }
        return predicate();
    }

  private:
    const Fixture& fixture_;
    ConfigRuntime config_;
    test::ScriptedTdRuntime* runtime_ = nullptr;
    std::unique_ptr<TdClient> client_;
    test::ScriptedClient client_id_{};
    std::size_t sent_count_ = 1;
    std::unique_ptr<AutoDownloadService> worker_;
};
} // namespace

TEST_CASE("auto-download config rejects invalid rules and matches chat IDs, types and folders",
          "[auto-download][config]") {
    const Fixture fixture;
    const config::Store store((fixture.root / "config.toml").string());
    auto loaded = store.load();
    REQUIRE(loaded);
    auto rule = loaded.snapshot->accounts.at("main").auto_download.front();
    CHECK(rule.max_bytes == 5);
    CHECK(auto_download_chat_matches(rule, chat(message(1, 1))));
    auto other = chat(message(1, 1));
    other.id = -1002;
    CHECK_FALSE(auto_download_chat_matches(rule, other));
    rule.chat_types = {"basic_group"};
    CHECK(auto_download_chat_matches(rule, other));
    rule.exclude_chat_ids = {-1002};
    CHECK_FALSE(auto_download_chat_matches(rule, other));
    rule.chat_types.clear();
    rule.exclude_chat_ids.clear();
    rule.folder_ids = {9};
    other.chat_lists = {{TdChatListKind::Folder, 9, 0}};
    CHECK(auto_download_chat_matches(rule, other));
    other.kind = TdChatKind::Secret;
    CHECK_FALSE(auto_download_chat_matches(rule, other));
    for (const std::string extension :
         {"min_bytes = 6\n", "unknown = true\n", "folder_ids = [0]\n"}) {
        fixture.write_config(extension);
        CHECK_FALSE(store.load());
    }
}

TEST_CASE("auto-download publishes live media and catches up after restart without redownloading "
          "archives",
          "[auto-download]") {
    const Fixture fixture;
    Session session(fixture);
    session.start(1000, message(10, 999));
    REQUIRE(Session::eventually([&] { return session.checkpoint_is(1000); }));
    session.live(message(20, 1001));
    session.complete(20);
    session.stop();

    session.start(1100, message(30, 1050));
    session.respond(TdFunctionKind::GetChatMessageByDate, message(10, 999));
    TdMessages page;
    page.messages = {message(30, 1050), message(25, 1040), message(24, 1030, true),
                     message(23, 1020), message(22, 1010), message(20, 1001),
                     message(10, 999)};
    page.total_count = static_cast<std::int32_t>(page.messages.size());
    session.respond(TdFunctionKind::GetChatHistory, page);
    session.complete(30);
    session.respond(TdFunctionKind::GetDownloadMessage, media(25, 6));
    session.respond(TdFunctionKind::GetDownloadMessage, media(23, 5, false));
    session.respond(TdFunctionKind::GetDownloadMessage, media(22));
    session.respond(TdFunctionKind::GetSuggestedFileName, TdSuggestedFileName{"file.exe"});
    session.respond(TdFunctionKind::GetDownloadMessage, media(20));
    session.respond(TdFunctionKind::GetSuggestedFileName, TdSuggestedFileName{"file (1).PDF"});
    REQUIRE(Session::eventually([&] { return session.checkpoint_is(1100); }));
    CHECK_FALSE(std::filesystem::exists(fixture.root / "archive/42/-1001/10"));
    CHECK_FALSE(std::filesystem::exists(fixture.root / "archive/42/-1001/25"));
    CHECK_FALSE(std::filesystem::exists(fixture.root / "archive/42/-1001/24"));
    CHECK_FALSE(std::filesystem::exists(fixture.root / "archive/42/-1001/23"));
    CHECK_FALSE(std::filesystem::exists(fixture.root / "archive/42/-1001/22"));

    session.stop();
    session.start(1500, message(40, 1200));
    session.respond(TdFunctionKind::GetChatMessageByDate, message(10, 999));
    TdMessages interrupted_page;
    interrupted_page.messages = {message(40, 1200), message(10, 999)};
    interrupted_page.total_count = 2;
    session.respond(TdFunctionKind::GetChatHistory, interrupted_page);
    session.respond(TdFunctionKind::GetDownloadMessage, media(40));
    session.respond(TdFunctionKind::GetSuggestedFileName, TdSuggestedFileName{"file.PDF"});
    session.respond(TdFunctionKind::DownloadFile, TdError{500, "unavailable"});
    REQUIRE(
        Session::eventually([&] { return session.checkpoint_is(1500) && session.pending_chat(); }));

    session.stop();
    session.start(2000, message(40, 1200));
    session.respond(TdFunctionKind::GetChatMessageByDate, message(10, 999));
    session.respond(TdFunctionKind::GetChatHistory, interrupted_page);
    session.complete(40);
    REQUIRE(Session::eventually(
        [&] { return session.checkpoint_is(2000) && !session.pending_chat(); }));
}

TEST_CASE("auto-download retains an unsettled TDLib download across configuration reload",
          "[auto-download]") {
    const Fixture fixture;
    Session session(fixture);
    session.start(1000, message(10, 999));
    REQUIRE(Session::eventually([&] { return session.checkpoint_is(1000); }));
    session.live(message(20, 1001));
    session.respond(TdFunctionKind::GetDownloadMessage, media(20));
    session.respond(TdFunctionKind::GetSuggestedFileName, TdSuggestedFileName{"file.PDF"});
    const auto pending = session.receive_request(TdFunctionKind::DownloadFile);

    fixture.write_config("min_bytes = 1\n");
    session.respond_reconcile_start(1010, message(30, 1002));
    session.respond(TdFunctionKind::GetChatMessageByDate, message(10, 999));
    TdMessages page;
    page.messages = {message(30, 1002), message(20, 1001), message(10, 999)};
    page.total_count = 3;
    session.respond(TdFunctionKind::GetChatHistory, page);
    session.respond(TdFunctionKind::GetDownloadMessage, media(30));
    session.respond(TdFunctionKind::GetSuggestedFileName, TdSuggestedFileName{"file.PDF"});
    // The first synchronous download is still active; the second message
    // must not issue another downloadFile before moving to the next locator.
    session.respond(TdFunctionKind::GetDownloadMessage, media(20));
    session.respond(TdFunctionKind::GetSuggestedFileName, TdSuggestedFileName{"file.PDF"});
    REQUIRE(
        Session::eventually([&] { return session.checkpoint_is(1010) && session.pending_chat(); }));
    CHECK_FALSE(std::filesystem::exists(fixture.root / "archive/42/-1001/30/file.PDF"));

    session.finish_request(pending, TdValue::from(TdError{500, "unavailable"}));
    session.live(message(31, 1011));
    session.complete(31);
}
