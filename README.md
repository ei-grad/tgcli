# tgcli

A fast, single-binary Telegram CLI built in C++ on [tdlib/td](https://github.com/tdlib/td) —
for humans at the shell and for AI agents alike.

```bash
tgcli chats -n 20
tgcli read @somechannel -n 50
tgcli send @user "hi there"
tgcli search "release notes" --global --json
tgcli wait-for --chat @buildbot --regex 'deploy (succeeded|failed)' --timeout 600
tgcli completion bash > ~/.local/share/bash-completion/completions/tgcli
```

**Status: v1.0.0 release candidate.** The local v1 contract and build version
are frozen, but no v1.0.0 tag or public package has been published.
[DESIGN.md](DESIGN.md) defines the contract; [TODO.md](TODO.md) records the
remaining external release evidence. Prepared AUR, Homebrew, and systemd assets
are documented in [docs/packaging.md](docs/packaging.md).

## Build and install

The development build needs CMake 3.24+, a C++20 compiler, Ninja, ccache,
Git, Python 3.10+, gperf, OpenSSL and zlib development headers. The test
suite also needs Node.js and Bash; install zsh to exercise its completion
tests (otherwise that test is reported as skipped).

On Ubuntu 24.04:

```sh
sudo apt-get install build-essential cmake ninja-build ccache git python3 \
  gperf libssl-dev zlib1g-dev nodejs zsh
```

On macOS, install the Xcode command-line tools and the build dependencies:

```sh
brew install cmake ninja ccache gperf openssl@3 node zsh
```

Build the pinned TDLib prefix once and reuse it. Both variables below are
required by the presets: the prefix supplies libraries and internal JSON
headers; the source checkout supplies the authenticated source-contract tests.
Distro TDLib packages do not provide the required internal headers.

```sh
export TDLIB_SRC="$HOME/.cache/tgcli-dev/td"
export TGCLI_TDLIB_PREFIX="$HOME/.cache/tgcli-dev/tdlib-a17f87c4cff7"
./scripts/build-tdlib.sh "$TGCLI_TDLIB_PREFIX"
cmake --preset release
cmake --build --preset release
ctest --test-dir build/release --output-on-failure
cmake --install build/release --prefix "$HOME/.local"
```

Put `$HOME/.local/bin` on `PATH` when installing there. The default install
also includes the man page, completions and systemd user-service template.
Prepared AUR/Homebrew definitions still have pre-release checksum placeholders;
see [packaging instructions](docs/packaging.md).

For Linux ThreadSanitizer testing, use Clang 18 and its matching compiler-rt
runtime, as the CI TSan profile does:

```sh
sudo apt-get install clang-18 libclang-rt-18-dev
cmake --fresh --preset tsan -DCMAKE_CXX_COMPILER=clang++-18
setarch "$(uname -m)" -R cmake --build --preset tsan
setarch "$(uname -m)" -R ctest --preset tsan
```

Keep the `TDLIB_SRC` and `TGCLI_TDLIB_PREFIX` exports from the build example.
`--fresh` avoids reusing a cache configured with a different compiler. The
TSan preset excludes real TDLib tests because the shared prefix is
uninstrumented. Under Linux Clang TSan, the allocation and callback-safety
probes use the shared compiler-rt runtime so their global `new`/`delete`
replacements can interpose it. Both probes still run; the main binary and
unit-test target retain their normal runtime linkage.
GCC 13's TSan runtime does not intercept
`pthread_mutex_clocklock`, which libstdc++ 13 uses for timed mutex waits with
the steady clock; it can consequently report an unlock of an unlocked mutex
for a valid contended lock. Clang 18's runtime covers that operation. Debug,
ASan and macOS builds keep their existing compiler selection.

## First login and read-only use

Obtain your Telegram application `api_id` and `api_hash` at
[my.telegram.org](https://my.telegram.org). Run login from a terminal; it
prompts for app credentials and the required authentication challenges:

```sh
tgcli login
TGCLI_ALLOW_WRITE=0 tgcli me
TGCLI_ALLOW_WRITE=0 tgcli chats -n 20
TGCLI_ALLOW_WRITE=0 tgcli --json read @somechannel -n 50
```

`login` creates the initial `main` account and stores its application
credentials in the private configuration. Phone codes, 2FA passwords and bot
tokens are entered through hidden prompts or configured credential hooks;
do not place them in command arguments. QR login uses `tgcli login --qr`;
bot login uses `tgcli login --bot` and prompts for the token.

For a second account, run `tgcli account add work`, then
`tgcli --account work login`. Select the default with `tgcli account use work`.
Configuration lives at `${XDG_CONFIG_HOME:-$HOME/.config}/tgcli/config.toml`.
`tgcli account show main` reports paths and credential sources without values.

`TGCLI_ALLOW_WRITE=0` denies Telegram writes even when configuration grants
them. To perform a deliberate write, remove that deny and pass `--allow-write`;
use `--dry-run` first to inspect its plan. Destructive operations additionally
require confirmation. `tgcli <command> --help` shows command options;
`tgcli schema --all <command>` prints its result/item/error contracts.

## Automatic media archives

Add rules to the account in `config.toml` to download matching new media into
TDLib's cache and copy it to a persistent local archive. For example:

```toml
[[accounts.main.auto_download]]
name = "receipts"
chat_ids = [-1001234567890]
folder_ids = [2]
media_types = ["document", "photo"]
extensions = ["pdf", "jpg", "png"]
direction = "incoming"
max_bytes = 20971520
min_free_bytes = 5368709120
archive_dir = "/path/to/telegram-archive"
```

Select chats by numeric IDs (`tgcli chats`), `chat_types` (`private`,
`basic_group`, `supergroup`, `channel`), or Telegram `folder_ids` (`tgcli folder
list`). A match on any of these selectors is sufficient; `exclude_chat_ids`
excludes specific chats from a rule. The available media types are `animation`,
`audio`, `document`, `photo`, `sticker`, `video`, `video_note` and `voice_note`.
`max_bytes` is required; optional `min_bytes`, `extensions`, `direction`
(`any`, `incoming`, `outgoing`) and `min_free_bytes` further constrain the rule.
The default free-space reserve is 1 GiB. Unknown file sizes are skipped.

The authenticated account daemon reloads the rules automatically. After a
daemon restart, `tgcli login` restores the saved TDLib session. A new rule
starts at its activation time and catches up on available missed messages when
the daemon restarts. Rules are identified by their unique name. The archive
uses `<archive_dir>/<user_id>/<chat_id>/<message_id>/<filename>`, and a second
run reuses previously stored copies. Choose an absolute archive path outside
all account data/state directories. The daemon creates missing directories.
It logs periodic download statistics to stderr. Removing a rule stops future
downloads; existing archive files are retained. Protected, self-destructing
and unavailable media are skipped.

## Target v1 highlights

- **No cache ceremony** — tdlib's local database serves reads instantly and
  fetches from the server on miss; server-side full-text search included.
- **Fail-closed writes** — reads are free, but acting on behalf of the
  account requires an explicit grant: `--allow-write` per call,
  `TGCLI_ALLOW_WRITE=1` per environment, or `allow_write = true` granted once
  in the account config for ceremony-free everyday use. `TGCLI_ALLOW_WRITE=0`
  is a hard deny overriding any standing grant — the one-variable sandbox for
  agent harnesses. Destructive actions additionally require confirmation
  (`--yes` when scripted).
- **Agent-friendly** — plain JSON output (no envelopes), stable schemas,
  meaningful exit codes, `--dry-run`, idempotency keys.
- **Streaming primitives** — `listen` (NDJSON updates) and `wait-for`
  (block until a matching message arrives).
- **Reviewed raw subset** — selected-B `tgcli raw -` is stdin-only; its
  independently accepted pinned policy admits 54 typed functions and denies
  the other 947. It is a deliberately narrow reviewed subset, not general
  access to the full TDLib API.
- **Daemon-first** — a per-account daemon (auto-spawned, zero setup) owns the
  tdlib client: ~instant CLI startup, safe concurrent commands, and a local
  DB that stays continuously warm.
- **Multi-account**, fully isolated state per account.

## License

[MIT](LICENSE).
