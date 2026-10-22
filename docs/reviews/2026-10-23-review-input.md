# Ревью tgcli (ei-grad/tgcli, main @ 8411814, 2026-10-22)

## 1. Резюме

tgcli — это C++20 CLI для Telegram поверх tdlib с архитектурой «тонкий клиент + демон на аккаунт», очень строгой моделью безопасности (fail-closed write gate, аудит с fsync, идемпотентность, no-follow файловые операции) и объёмной нормативной спецификацией (DESIGN.md, 9370 строк / 523 КБ). Код в целом аккуратный, дисциплинированный и хорошо протестирован на уровне fake-boundary (1452 теста, все зелёные локально, TSan чистый), но:

- **Версия 1.0.0-RC не готова к релизу.** Найдены дефекты, которые ломают основные пользовательские сценарии против реального TDLib и не могут быть пойманы существующими тестами, потому что фейк TDLib закодирован с теми же неверными допущениями: `search --chat` падает на любом непустом ответе сервера (по DB-пути — на полной странице); `chats` с курсором, `unread` и резолвинг по названию чата обрезаются первыми 100 чатами на «тёплом» демоне; `--idempotency-key` с любой M6-командой даёт INTERNAL; `account remove` не может работать на macOS; после первой записи (send и т.п.) preflight аудита, по чтению кода, отвергает v2-записи и блокирует все последующие команды аккаунта (нужна живая проверка — в тестах этот путь не собран).
- **CI никогда не был зелёным** (13 из 13 прогонов failure), macOS-тесты не компилируются, CI переведён на ручной запуск, ночной test-DC падает каждую ночь из-за ненастроенных секретов. Живого E2E-подтверждения M1–M6 не существует, что TODO.md честно признаёт.
- **Процесс из REVIEW.md на практике не применялся**: 0 PR, 50 прямых коммитов в main, первый — импорт 233 тыс. строк. Спецификация избыточно плотная, местами внутренне противоречива, часть нормативного текста — на русском внутри английского документа; для нового человека или агента порог входа очень высокий.
- Smoke-проверка без логина показала хорошую устойчивость демона (мусор на сокете, параллельные запросы, idle_exit, SIGTERM) и чистую валидацию аргументов, но и ряд UX-проблем первого запуска (отсутствующие XDG-родители, `version` без аккаунта, 60-секундное молчание при неудачном спавне демона).

Оценка: **сильная инженерная база с серьёзными дефектами на стыке с реальным TDLib и с нерабочей релизной/CI-инфраструктурой**. До тега v1.0.0 нужно: починить 5–6 high-дефектов, восстановить автоматический CI (включая macOS), прогнать test-DC хотя бы один раз, и существенно упростить документацию.

## 2. Что это и как устроено (карта функциональности)

**Роли.** Один бинарник. Каждый вызов `tgcli` — тонкий клиент (`src/main.cpp`, `src/cli/`): CLI11 разбирает argv (~80 подкоманд), сворачивает клиентское окружение (`TGCLI_ACCOUNT`, `TGCLI_ALLOW_WRITE` → тристейт, `TGCLI_MEDIA_DIR`, isatty) в 9-полевой `RequestContext`, выбирает аккаунт (`--account` > `TGCLI_ACCOUNT` > `default_account` > неявный `main`) и отправляет один JSONL-кадр `Request` в unix-сокет `$XDG_RUNTIME_DIR/tgcli/<account>.sock` (fallback `$TMPDIR/tgcli-<uid>/`). Если сокета нет — fork+setsid+exec `tgcli daemon run --account <name>`, ожидание сокета, handshake `hello` (протокол 3; при несовпадении — остановка старого демона через замороженный `.ctl`-сокет и перезапуск). Три команды не ходят в демон: `completion`, `schema`, `account add|list|show|use` (config-global, in-process). Клиент владеет TTY: challenge-кадры (код, пароль, подтверждение destructive) запрашиваются у пользователя с отключённым echo и возвращаются как `answer`.

**Демон** (`src/daemon/server.cpp`, `dispatch.cpp`): принимает только peer с тем же uid (SO_PEERCRED/getpeereid), hello-first, один запрос на соединение, проверка `request.account == frozen account`, лимит кадра 16,8 МБ, дедлайн 60 с по умолчанию (unlimited для listen/wait-for/download/fetch). Каждый обработчик зарегистрирован со статическим дескриптором `Read|AuthBootstrap|Write|Destructive`; перед обработчиком выполняются preflight-проверки незавершённого удаления аккаунта (tombstone) и незавершённого logout-аудита.

**Ядро TD** (`src/core/`): `TdClient` владеет `ClientManager` и потоком receive; граница — type-erased `TdValue`, `td_api.h` не выходит за пределы core/ и .cpp команд (инвариант соблюдён, проверено grep'ом). `authorize_td_send` — единственная точка допуска любого TD-вызова: проверка поколения клиента, auth-последовательности, состояния и статической политики функции. Лог TDLib зафиксирован на ERROR до создания клиента. Auth FSM — 13 состояний; `AuthBootstrap` — закрытый allowlist функций логина.

**Read path** (`resolver.cpp`, `chats_commands.cpp`, `read_commands.cpp`, `m2_read_commands.cpp`, `fetch_*`, `saved_commands.cpp`): селекторы (id, @username, t.me-ссылки, подстрока названия по Main+Archive), пагинация с самодостаточными base64url-курсорами, `read` с грамматикой таймстемпов/топиков, `search` (только серверный), `chat info/members`, `fetch` для прогрева локальной БД, `saved tags/search`.

**Write path** (`write_kernel.cpp` + `write_commands.cpp` + `m6_write_commands.cpp`): единый двухэпоховый транзакционный движок: admit → plan → (confirm для destructive) → config CAS → durable audit intent → insert-if-absent в idempotency.db → dispatch в TD → checkpoint/outcome → cleanup. 17 M3-операций (send/edit/delete/forward/react/pin, chat mark-read/mute/pin/archive/join/leave, saved attach) и 24 M6-мутации (contact/folder/topic/chat admin/session terminate/storage optimize). Dry-run завершается после планирования без мутаций и без записи на диск.

**Streaming** (`stream_*`): 32 слота подписок, SPSC-очереди по 1024 элемента, нормализация обновлений в фиксированных аренах (без аллокаций в hot path), `listen` (NDJSON) и `wait-for` (RE2, `--after` со сканом локальной истории).

**Raw** (`raw_*`): `raw -` только из stdin, парсинг один раз, политика 54 допущенных / 947 запрещённых функций TDLib с пиннингом по digest, отдельный hash-only аудит v3 (`raw-audit-v3.jsonl`).

**Файлы** (`download_*`, `file_spool.cpp`, `removal_filesystem.cpp`): no-follow descriptor-walk, O_EXCL temp 0600, `renameat2(RENAME_NOREPLACE)`, двухпроходный spool с SHA-256 и ревалидацией идентичности, удаление аккаунта с проверкой mount boundary (statx STATX_MNT_ID).

**Персистентное состояние** на аккаунт: `config.toml` (0600, lock + CAS по снимку), `audit.log` (смешанные v1/v2 записи, ротация 32 МиБ × 4), `idempotency.db` (канонический JSON, tmp→fsync→rename), `spool/`, `tdlib.log`, `removals/` (tombstones), плюс `raw-audit-v3.jsonl`.

## 3. Методика

- Статическое ревью 16 агентами-ревьюерами по подсистемам и сквозным линзам (безопасность, соответствие спецификации, UX/эргономика), 187 сырых находок → 166 после дедупликации; независимая состязательная верификация (два скептика на находку: трассировка кода и сверка со спецификацией/тестами) — выполнена частично, см. приложение; статус каждой находки указан.
- Собственная ручная верификация ключевых утверждений по коду tgcli и по исходникам закреплённого TDLib (a17f87c4).
- Сборка tdlib и tgcli, полный прогон тестов (Debug, TSan), clang-format, smoke-проверка бинарника без авторизации в изолированном `$HOME`.
- Анализ состояния CI на GitHub (workflow runs, логи упавших джобов).
- **Не проверялось**: поведение против реального аккаунта (в облачной сессии нет логина). Все утверждения о поведении с живым TDLib основаны на чтении кода tgcli и TDLib.


## 4. Что проверено локально (контейнер, Linux x86_64, 4 CPU, без логина в Telegram)

### Сборка и тесты
| Проверка | Результат |
|---|---|
| `scripts/build-tdlib.sh` (tdlib a17f87c4, v1.8.65) | собрался за ~15 мин, нужен `gperf` (в скрипте/README не упомянут) |
| Debug-сборка tgcli с `-DTGCLI_WERROR=ON` (gcc 13) | чисто, без предупреждений |
| `ctest` Debug, `-j4` | 1451/1452 за 262 с; единственный провал — `command-registry-completion-zsh`, потому что в системе не было `zsh`; после установки zsh 1452/1452 |
| `ctest` TSan (fake-boundary suite, `-LE tdlib`) | 1362/1362 за 24 мин, 0 предупреждений ThreadSanitizer |
| `clang-format --dry-run -Werror` по src/ и tests/ | чисто |
| Тест `logout terminal gate orders TD errors and progress against deadline` (падал в CI под ASan) | 10/10 проходов локально в Debug — похоже на таймингово-зависимый тест, нестабильный на медленных раннерах |

### Состояние CI на GitHub (ei-grad/tgcli, main @ 8411814)
- Все 13 запусков workflow `CI` завершились failure; зелёного прогона нет ни одного.
- Последний прогон (ручной dispatch, 2026-09-06): `test (asan)` зелёный (46 мин), `test-macos` красный — тесты не компилируются на macOS SDK: `tests/td_client_test.cpp:40` вызывает `::mkdtemp` без `<unistd.h>` (на Darwin он объявлен там, а не в `<stdlib.h>`). Lint, Debug и TSan в этом прогоне не выбирались.
- Предыдущий прогон (push, 2026-09-04): macOS падал на `std::quick_exit` + `-Wunused-value`, ASan-прогон упал на таймингово-зависимом logout-тесте.
- Коммит 8411814 перевёл `ci.yml` на `workflow_dispatch` only: CI больше не запускается автоматически ни на push, ни на PR. REVIEW.md §4 («All required CI green») фактически не обеспечивается.
- Ночной `Telegram test DC` падает каждую ночь (runs 36–50) на шаге «Materialize private test fixtures»: секреты `TGCLI_TEST_DC_*` в репозитории не настроены. Живого E2E-подтверждения M1–M6 нет (что честно отмечено в TODO.md как незакрытые пункты).
- PR в репозитории нет (0), вся история — 50 прямых коммитов в main, первый из них — единовременный импорт 443 файлов / 233 тыс. строк (2026-08-26). Процесс из REVIEW.md на практике не применялся.
- В логах CI после ASan-прогона: `Terminate orphan process: pid (15349)` — тесты оставляют после себя живой демон (воспроизвёл локально дважды: после Debug- и TSan-прогонов остаётся `tgcli daemon run --account main` с XDG-каталогами `/tmp/tgcli-cli-test-<pid>`).

### Smoke-проверка бинарника без авторизации (изолированный $HOME)
Работает как задумано:
- `--help`, `completion bash|zsh|fish` (байт-в-байт совпадают с `completions/`), `schema <cmd>` для всех 82 листовых команд реестра (кроме `completion`, `daemon run`, `schema` — у них результата нет по дизайну), `doctor` (с автоспавном демона), `account add|list|show|use|remove`, `daemon status|stop|restart|run` (foreground + SIGTERM → exit 0, сокет убран), `idle_exit`.
- Валидация аргументов: `-n 0`, `--since garbage`, невалидный regex, `--types bogus`, невалидный UTF-8, нулевой message id, `--timeout -1`, `--full`, `raw` из argv — везде структурированный `USAGE`/exit 2 в stderr; stdout — только данные.
- Гейт записи и подтверждение: `account remove` без гранта → `WRITE_DENIED`/6, с грантом без `--yes` и без TTY → `CONFIRMATION_REQUIRED`/6 с планом (пути удаления, снимок конфига), с `--allow-write --yes` → удаляет, пишет tombstone и `removals/audit.log`.
- Демон переживает мусор на сокете: невалидный JSON, вложенность 100 000 скобок, строка 8 МиБ, пустые строки, hello с протоколом 99, запрос с id 2^64 — на всё отвечает `USAGE`/`PROTOCOL_MISMATCH` и остаётся жив; 20 параллельных `doctor` — все exit 0.
- Секреты: `TGCLI_API_HASH` не попадает ни в `-v`-диагностику, ни в `tdlib.log`, ни в environ демона.
- Креды из `TGCLI_API_ID`/`TGCLI_API_HASH` применяются только при спавне демона (как и описано в §9): если демон уже запущен без них, `login` продолжает просить api_id.

Найденные проблемы (воспроизведены):
1. **Первый запуск падает, если нет родительских XDG-каталогов.** Если не существует `~/.local/share` (контейнер, свежий системный пользователь, systemd-сервис с чистым $HOME), `login` завершается `CONFIG_INVALID {"path": ".../config.toml","reason":"io_error"}` «authentication bootstrap failed» — ошибка указывает на config.toml, хотя причина — отсутствие каталога данных; tgcli создаёт только свой поддиректорий `tgcli/accounts/<name>/tdlib`, а родителя — нет. То же с `account add` при отсутствии `~/.config`. Все `BootstrapFailure` кроме Hook/Timeout/Conflict схлопываются в один «io_error» (`login_commands.cpp:1102`).
2. **`tgcli version` без настроенного аккаунта → `ACCOUNT_NOT_FOUND`, exit 4**, при этом `doctor` в той же ситуации работает и спавнит демон для неявного `main`. Первая же команда после установки — ошибка.
3. **Если демон не смог стартовать** (например, каталог состояния недоступен для записи), любая команда молча ждёт 60 с и завершается `GENERIC` «timed out waiting for daemon socket» без причины; `--timeout 3` на это ожидание не влияет (измерено: 60 с в обоих случаях).
4. **`--idempotency-key` с M6-командами (`contact add`, `chat set-title`, `folder create` и т.д.) → `INTERNAL`, exit 1** «request context: 'idempotency_key' is unsupported for this command» — сериализатор кадра (`src/proto/frame.cpp:299`) допускает ключ только для M3-операций, хотя DESIGN §4.9 обещает идемпотентность для 22 M6-операций, а CLI и диспетчер её принимают.
5. Порядок проверок: NOT_AUTHED (3) всегда раньше DENIED (6), и сообщение для `send` без гранта — «resolve requires an authenticated account». Песочницу `TGCLI_ALLOW_WRITE=0` нельзя проверить, не залогинившись.
6. Мелочи: `--no-color` в `--help` описан как «disable colored output», хотя это no-op; `account list` в человеческом режиме печатает `next: null`; `chats -n abc` и `tgcli foo` дают `argument: null`; тест completion-zsh при отсутствии zsh падает с «zsh failed: undefined» вместо понятного skip/сообщения.

## 5. Критичные и высокие находки

Статус: ✅ — подтверждено мной по коду/эксперименту; ✔ — подтверждено агентами-верификаторами; ◻ — только ревьюер, верификация не завершилась.

### H1. `search --chat` отвергает маркер продолжения, который TDLib всегда возвращает ✅
`src/daemon/m2_read_commands.cpp:907` требует `next_from_message_id < id последнего сообщения страницы`. В закреплённом TDLib (`MessagesManager.cpp:7553`, серверный путь) `next_from_message_id` присваивается id каждого сообщения в цикле, т.е. равен **последнему** id; по DB-пути (`18647`) — минимальному id, и обнуляется только если результатов меньше `limit`. Семантика `from_message_id` в TDLib эксклюзивная, поэтому TDLib прав, а tgcli — нет. Итог: любой непустой серверный ответ (и любая полная страница из локальной БД) → `PAGINATION_INVALID {"reason":"marker_not_advancing"}`, exit 1, без вывода. Тест `tests/m2_read_commands_test.cpp:825` закрепляет именно это неверное поведение. Поиск по чату — одна из заявленных в README возможностей — фактически не работает.

### H2. `chats` с курсором, `unread` и резолвинг по названию обрезаются первыми 100 чатами на «тёплом» демоне ✅
`chats_commands.cpp:423`, `:746`, `resolver.cpp:946`: цикл «`getChats(prefix_limit)` → `loadChats`» при 404 от `loadChats` возвращает префикс, прочитанный с *текущим* `prefix_limit` (стартует с 100). Но 404 означает «всё уже загружено», и если список уже полностью загружен ранее (после `unread`, предыдущего резолвинга по названию, или долгой жизни демона), `getChats(100)` отдаёт лишь 100 первых чатов, а остальные никогда не читаются. Последствия: `chats --cursor` за пределами ранга 100 возвращает `{"items":[],"next":null}`; `unread` молча пропускает непрочитанные чаты ниже 100-го; `read "Dev Team"` даёт NOT_FOUND или, хуже, резолвит в другой чат с похожим названием. Фейк в тестах воспроизводит ту же модель, поэтому suite зелёный.

### H3. `--idempotency-key` с любой M6-командой → INTERNAL, exit 1 ✅ (воспроизведено)
`src/proto/frame.cpp:299` (`validate_idempotency`) допускает ключ только для 17 M3-операций; `main.cpp`, `dispatch.cpp` и DESIGN §4.9 заявляют 22 идемпотентные M6-операции. `tgcli --idempotency-key k contact add 123456` → `{"error":{"code":"INTERNAL","message":"request context: 'idempotency_key' is unsupported for this command"}}`. Тест `frame_test.cpp:298` закрепляет противоречащий allowlist; ни один контрактный тест не гоняет M6-мутацию с ключом.

### H4. После первой M3/M6-записи preflight logout-аудита отвергает все v2-записи ◻ (по коду — подтверждается; нужна живая проверка)
Команды из `uses_logout_preflight` (`commands.cpp:71`: me, doctor, chats, send, msg *, chat *, raw, …) вызывают `LogoutCoordinator::preflight` → `LogoutAuditLog::inspect()` (`logout_audit.cpp:492`), который прогоняет **каждую** строку `audit.log` через `consume_audit_line` (`:345`), а та возвращает false для любой записи с `command != "logout"` → `path_invalid` → `AUDIT_UNAVAILABLE` (exit 6). Кернел записи добавляет в тот же `audit.log` записи `schema_version: 2` с `command: "send"` и т.д. Смешанный v1/v2-сканер существует (`account_audit.cpp:3981` использует `LogoutAuditRecordAdapter` только для v1-записей), но preflight запросов его не использует. Почему тесты не ловят: ни один тест, где работает `WriteKernel`/`AccountAuditLog`, не подключает `LogoutCoordinator` (в production он подключён: `daemon_run.cpp:296`). Если это подтвердится вживую — после первого `send` аккаунт становится неработоспособным до ручной чистки `audit.log`. Проверка занимает минуту на реальном аккаунте: `send` в Saved, затем `me`.

### H5. `account remove` не может работать на macOS ✅ (по коду)
`removal_filesystem.cpp:114`: `mount_identity()` реализован только через Linux `statx(STATX_MNT_ID)`; на любой другой платформе (и на Linux с ядром < 5.8) возвращает nullopt, `same_mount()` → `mount_boundary`, и `capture_removal_root()` (вызывается из планировщика для data- и state-корней) падает всякий раз, когда каталог аккаунта существует. Тесты подменяют `mount_identity` хуком, а macOS CI ни разу не дошёл до тестов. macOS заявлен как релизная платформа (universal binary, Homebrew).

### H6. `listen`/`wait-for`: доставка не быстрее ~500 элементов/с на подписку, всплески → STREAM_OVERFLOW ✅ (по коду)
`stream_subscription.cpp:436-452`: цикл доставки спит до следующего тика (`kStreamWorkerPollInterval = 2 ms`, `stream_limits.hpp:23`) и за итерацию `deliver_item()` отдаёт ровно один элемент. Очередь — 1024 элемента. Реконнект или активная группа легко дают >1000 обновлений за секунду (message + chat_change + read_inbox на сообщение) → очередь переполняется при простаивающем потребителе, подписка завершается `STREAM_OVERFLOW`. Противоречит заявлению спецификации, что «nonempty work is bounded by admitted items».

### H7. Цикл accept выходит навсегда при EMFILE/ENFILE/ENOMEM — демон-зомби ✅ (по коду)
`server.cpp:566-572`: любой errno кроме EINTR/EAGAIN/EWOULDBLOCK/ECONNABORTED → `break` без `request_stop()`; поток accept завершается, но демон продолжает держать `daemon.lock` и сокет. Новые клиенты подключаются (backlog), ждут hello до дедлайна и падают; autospawn не помогает, потому что lock занят. Лечится только `daemon stop`/SIGTERM/idle_exit.

### H8. CI не запускается автоматически и ни разу не был зелёным ✅
`.github/workflows/ci.yml` — только `workflow_dispatch` (коммит 8411814 «ci: make CI profiles manually selectable» убрал push/pull_request). Все 13 прогонов — failure; на HEAD падает `test-macos` на этапе компиляции тестов (`tests/td_client_test.cpp:40`: `::mkdtemp` без `<unistd.h>`, на Darwin он не в `<stdlib.h>`), а до этого — `std::quick_exit` + `-Wunused-value` и таймингово-зависимый logout-тест под ASan. Ночной `test-dc.yml` падает каждую ночь на «Materialize private test fixtures» (секреты `TGCLI_TEST_DC_*` не заданы). REVIEW.md §4 («All required CI green») не обеспечивается механически; branch protection невозможен.

### H9. Релизный Linux-рецепт, вероятно, не проходит собственный ctest ◻ (по коду — правдоподобно)
`scripts/release/build-linux-musl.sh:407-412` собирает только цель `tgcli_unit_tests`, после чего запускает `ctest --test-dir app` по всем зарегистрированным тестам; `tests/CMakeLists.txt` регистрирует ещё `tgcli_cancellation_allocation_test` и `tgcli_stream_callback_safety_tests` как отдельные исполняемые цели без `add_dependencies` — ctest сообщит «Not Run». Кроме того, source-contract тесты требуют git-checkout TDLib, а рецепт подаёт распакованный архив. Release workflow ни разу не выполнялся (тега нет), так что это латентно.

### H10. Аудит: квадратичная инспекция и неосвобождаемые spool-holds ◻ (safety-kernel, не верифицировано)
`account_audit.cpp:4127`: `inspect_unfinalized` для каждого v2-intent заново читает и парсит все предыдущие строки всех сегментов, и инспекция запускается на каждом checkpoint/outcome — O(N²) по числу групп; при нескольких тысячах записей время записи вырастает до дедлайна. `account_audit.cpp:4291`: `prepare_append` заново создаёт hold для каждой завершённой группы со `spool_ready`, их никто не освобождает, при заполнении всех четырёх ротационных слотов такими сегментами — постоянный `AUDIT_UNAVAILABLE/capacity_exhausted`. Оба утверждения требуют проверки, но заслуживают внимания до релиза: они описывают деградацию под реальной нагрузкой агента-харнесса.

### Подтверждённые проблемы первого запуска и эргономики (medium, воспроизведены) ✅
- **XDG-родители не создаются**: без `~/.local/share` `login` падает с `CONFIG_INVALID {"path":".../config.toml","reason":"io_error"}` «authentication bootstrap failed» (ошибка указывает не на ту причину; `login_commands.cpp:1102` схлопывает все `BootstrapFailure` в один `io_error`); без `~/.config` то же с `account add`.
- **`tgcli version` без настроенного аккаунта → ACCOUNT_NOT_FOUND exit 4**, при этом в тех же условиях `doctor` работает и спавнит демон для неявного `main`; `version` для настроенного аккаунта тоже спавнит долгоживущий демон и создаёт БД TDLib — для `RUN tgcli version` в Dockerfile это сюрприз.
- **Неудачный старт демона невидим**: каталог состояния недоступен для записи → любая команда ждёт 60 с и завершается `GENERIC "timed out waiting for daemon socket"` без причины; `--timeout 3` на это ожидание не влияет (измерено: 60 с).
- Порядок проверок: `NOT_AUTHED` всегда раньше `WRITE_DENIED`, сообщение для `send` без гранта — «resolve requires an authenticated account».

## 6. Существенные находки (medium) по областям

**Клиент/протокол.** Обычный `Result` пишется в stdout через `fputs` без проверки ошибки — при ENOSPC/EIO файл пустой, а exit 0 (`client.cpp:183`, ✔). `daemon status` в окне старта демона отвечает `DAEMON_CONTROL_FAILED/surface_invalid` exit 1 (`client.cpp:1658`, ✔). После спавна демон наследует все fd ≥ 3 и cwd вызывающей оболочки (`client.cpp:500`). `--help` подкоманд не показывает ни одной глобальной опции (`--json`, `--allow-write`, `--dry-run`, `--yes`, `--timeout`, `--cursor`), т.е. ровно тех, что нужны (`main.cpp:2004`). Ошибки разбора argv теряют имя аргумента (`"argument": null`, `main.cpp:242`). Ошибки `NOT_AUTHED`/`WRITE_DENIED`/`CONFIRMATION_REQUIRED` не называют лекарство (`tgcli login`, `--allow-write`, `--yes`).

**Безопасность (единственная medium-находка).** Название чата вставляется в текст destructive-подтверждения без экранирования и пишется в TTY байт-в-байт (`write_commands.cpp:1265`, ✔): ESC/CSI/`\r` в названии группы позволяют переписать строку «leave chat "…"? [y/N]» — единственное место, где человек принимает решение. В остальном security-ревью не нашло ни одного пути записи в обход гейта, ни одной утечки секретов в argv/диск/лог; хуки `*_cmd` исполняются через `/bin/sh -c` с allowlist переменных окружения, `chdir("/")`, таймаутом и лимитом вывода, но наследуют заблокированные SIGTERM/SIGINT/SIGPIPE демона (`secret_hook.cpp:300`) — порождаемые `gpg-agent`/`pinentry` получают заблокированный SIGTERM.

**Демон.** Гонка «release admission vs terminal visible» может отвергнуть немедленный следующий запрос на том же соединении (`server.cpp:637`). `ensure_private_tree` требует 0700 от любого предка с подстрокой `/tgcli` в пути — пользователь `tgcli` с `/home/tgcli` 0755 не сможет запустить демон (`daemon_run.cpp:131`). DESIGN §10 описывает, что демон держит flock на `daemon.lock` всю жизнь; реализация отпускает flock сразу после записи (`daemon_lock.cpp:586`).

**Кернел записи/аудит.** Отмена клиентом после dispatch с `mutation_state=Possible|Confirmed` не пишет ни proof, ни outcome: группа остаётся открытой, idempotency-запись — pending (`write_kernel.cpp:1042`). Ротация M1-logout-аудита не учитывает pins/holds v2-стора (`logout_audit.cpp:116`). Fingerprint `chat set-photo` включает device/inode/mtime/ctime файла, так что повтор с тем же ключом после `cp` даёт IDEMPOTENCY_CONFLICT (`m6_write_commands.cpp:735`). `read`, `history` и `unread` обходят recovery-preflight'ы, которые спецификация применяет ко всем M2-командам (`commands.cpp:56`).

**Read path.** `--from @Username` с другим регистром → INTERNAL вместо резолвинга (`resolver.cpp:513`). Фикстуры фейка закрепляют неверную модель TDLib (см. H1/H2) — `tests/m2_read_commands_test.cpp:831`.

**Streaming.** `wait-for --after` фактически ограничен ~1023 сообщениями скана: каждая история-ключ тарифицируется как элемент очереди (`stream_wait_scanner.cpp:148`), хотя спецификация обещает «no raw scan cap». Конструкция `StreamService` при старте демона заполняет нулями >100 МиБ арен (`stream_storage.cpp:668`) — RSS-пол ~200 МБ у демона, который никогда не делал `listen`. «Липкая» ошибка нормализатора превращает все будущие `listen` на поколении в голый INTERNAL без диагностики (`stream_commands.cpp:185`).

**Raw.** `raw-audit-v3.jsonl` не ротируется, полностью перечитывается на каждый write-вызов и после 64 МиБ / 262 144 записей все write-raw навсегда падают `AUDIT_INCOMPLETE` (`raw_audit_log.cpp:143`). `audit_mutex_` — обычный `std::mutex`, удерживаемый на всё время сетевого ожидания TD; второй запрос блокируется на весь `--timeout` первого (`raw_commands.cpp:450`).

**Аккаунты/auth.** При сбое `api_id_cmd`/`api_hash_cmd` на TTY `login` спрашивает оба значения и записывает их plain в config.toml, **удаляя `*_cmd`-хуки** — секрет-хранилище молча превращается в plaintext (`login_commands.cpp:1048`). Доказательство удалённого logout при удалении аккаунта сразу отвечает `state_unproven` в состояниях `logging_out`/`closing` вместо ожидания (`account_removal_remote.cpp:637`).

**Файлы.** `DownloadEventQueue` подписывается на обновления в инициализаторе члена, объявленного раньше mutex/queue — гонка на unconstructed-членах на потоке receive (`download_commands.cpp:56`). Симлинк где угодно в пути состояния аккаунта (типично: `/home -> /export/home`, `~/.local/state` на другом диске) блокирует все реальные записи ошибкой `SPOOL_UNAVAILABLE {path:"spool/"}` без намёка на причину (`file_spool.cpp:1004`); аналогично ошибки прохода по пути источника download показываются как невалидный путь назначения (`download_filesystem.cpp:354`).

**Сборка/релиз.** `tgcli.link.map`, по которому верификаторы делают provenance-выводы, пишется последним линковавшимся бинарём — это `tgcli_unit_tests`, а не `tgcli` (`build-linux-musl.sh:389`). Релизные архивы содержат жёстко прописанные 7 schema-файлов вместо трёх каталогов + всех referenced-схем, которые обещает DESIGN §4.8/§13 (`release.yml:368`). `scripts/build-tdlib.sh` использует GNU-only `cp --parents -t` и `install -D` при явных macOS-ветках — на stock macOS падает после 30+ минут сборки (`build-tdlib.sh:76`); он же требует `gperf`, о котором нигде не сказано. Переменная `TDLIB_SRC`, без которой `cmake --preset debug` фатально падает, не документирована нигде, кроме комментария в скрипте и CI.

**Тесты.** 27 из 58 golden-входов для человеческих рендереров — рукописный JSON, не проверенный по схемам результата (`render_test.cpp:30`). Тесты оставляют после себя живой демон `tgcli daemon run --account main` (воспроизведено дважды; в логах CI — «Terminate orphan process»). Тест `command-registry-completion-zsh` при отсутствии zsh падает с «zsh failed: undefined» вместо понятного skip. Жёсткие верхние границы по wall-clock делают тесты flaky на sanitizer-раннерах (`account_commands_test.cpp:483`) — именно это и видно в CI.

**Документация/UX.** Нет документации первого запуска: откуда брать api_id/api_hash, что первая команда — `login`, где конфиг, что значат коды выхода; man-страница не описывает ни команд, ни опций, ни кодов. DESIGN §4.5 (182 строки нормативного контракта записи) написан по-русски внутри английской спецификации. Реестр команд недообъявляет глобальные опции (`--dry-run`, `--allow-write`, `--account`) для `account remove`/`daemon`, поэтому completion их не предлагает. У `search`, `chat info/members`, `download` и всех M6-команд нет человеческого рендерера — на TTY печатается pretty JSON; `chats` печатает ~16 строк на чат. Курированные сообщения не содержат имени отправителя, reply-to, forward-origin, имени/размера файла — агент не может ответить «кто это написал», а `--full` отклонён. `msg forward` требует строго возрастающие id, тогда как `read` печатает их по убыванию.

## 7. Низкие и информационные находки

Полный список (69 low + 39 info) — в приложении. Заслуживают упоминания: `report_fatal` вставляет текст исключения в JSON без экранирования (`main.cpp:52`); `FrameReader` пересканирует и зачищает весь буфер на каждую строку — O(N·chunk) на `listen` (`frame_io.cpp:140`); receive-поток без exception barrier — любое исключение подписчика вызывает `std::terminate` без чистого закрытия TDLib (`td_client.cpp:1633`); короткие auth-секреты остаются в moved-from временных строках (`td_runtime.cpp:328`); эмуляция `sd_notify` неправильно считает длину адреса для abstract-namespace `NOTIFY_SOCKET` (`daemon_run.cpp:113`); три разных парсера `retry_after` (`logout_commands.cpp:149`); RFC3339-парсер `--schedule` отвергает `t`/`z` в нижнем регистре и секунду 60; отрицательные message id принимаются в `--reply-to`/`msg delete`/`msg forward`; `HOME` unset даёт двойные слеши в XDG-fallback, которые затем отвергает проверка идентичности пути; `setChatMessageAutoDeleteTime` допущен в raw как Write, хотя настраивает удаление контента для всех участников.

## 8. Оценка кода, спецификации и процесса

**Код.** Качество реализации выше среднего: единообразный стиль (clang-format чист), fail-closed по умолчанию, тщательная работа с файловой системой (no-follow, O_EXCL, fsync в правильном порядке), ни одного `catch(...)`, глотающего ошибку без заявленного инварианта (найдены три спорных места в кернеле), инварианты CLAUDE.md (td_api.h, stdout-only-data, секреты) соблюдены. Слабые места — стыки между слоями, написанными как будто по разным частям спецификации (allowlist идемпотентности в frame.cpp vs dispatch.cpp; v1-only инспектор vs смешанный сканер аудита), и допущения о TDLib, которые никто не проверил против живого сервера (H1, H2). 92 тыс. строк на CLI — очень много; значительная часть объёма — это обслуживание спецификационных инвариантов (ревалидация, канонические байты, аудит, holds), а не функциональность.

**Тесты.** 1452 теста, политика «контрактные тесты через реальный dispatch с одним скриптовым фейком» в основном соблюдена. Но фейк TDLib — это модель, написанная теми же авторами по тем же допущениям; там, где допущение неверно (H1, H2), suite зелёный и бесполезен. Нет ни одного живого E2E-прогона. Часть тестов зеркалит текст реализации байт-в-байт (CI-контракт, packaging), часть имеет жёсткие тайминги.

**Спецификация.** DESIGN.md — 523 КБ нормативной прозы с частыми «exact», «frozen», «independently accepted». Для ревью это одновременно сила (есть что сверять) и проблема: документ не читаем целиком, дублирует себя, содержит устаревшие ссылки на номера строк кода (§4.6.1), смешивает языки, а его «замороженность» не подкреплена ни тегом, ни зелёным CI, ни живым E2E. Для агента-разработчика это означает, что любое изменение рискует «silent drift» просто потому, что найти все затронутые абзацы невозможно.

**Процесс.** REVIEW.md описывает PR-процесс с обязательным зелёным CI, но репозиторий ведётся прямыми коммитами в main, CI отключён от push/PR, и ни один прогон не был зелёным. TODO.md при этом честен: незакрытые пункты — именно живой test-DC, реальные релизные артефакты и публикация тега.

## 9. Рекомендации (по приоритету)

1. **Проверить вживую на реальном аккаунте** (минут 10): `send` в Saved → `me` (H4); `search --chat` с ≥1 совпадением (H1); `unread` → `chats --cursor` за пределы 100-го чата и `read "<название чата с рангом >100>"` (H2); `listen` без фильтров во время реконнекта (H6).
2. Починить H1–H3, H5, H7 и, если подтвердится, H4; переписать фикстуры фейка под реальную семантику `loadChats`/`next_from_message_id` (иначе фиксы не тестируемы).
3. Вернуть `push`/`pull_request` триггеры в `ci.yml`, починить macOS-компиляцию тестов (`<unistd.h>`), ослабить таймингово-зависимые тесты, настроить секреты test-DC и добиться хотя бы одного зелёного ночного прогона до тега.
4. Первый запуск: создавать XDG-родителей, сделать `version` локальной командой, показывать причину падения демона и уважать `--timeout` при спавне, добавить подсказки-лекарства в `NOT_AUTHED`/`WRITE_DENIED`/`CONFIRMATION_REQUIRED`, вывести глобальные опции в `--help` подкоманд.
5. Экранировать Telegram-текст в TTY-выводе (как минимум в подтверждениях).
6. Документация: короткий README/man с установкой, получением api_id/api_hash, первой командой, кодами выхода и переменными окружения; перевести §4.5 на английский; рассмотреть сокращение DESIGN.md до читаемого контракта плюс отдельных приложений.
7. Снять ограничения, которые ударят по агентам: ротация raw-аудита, квадратичная инспекция аудита (H10), 500 элементов/с в стриминге, RSS-пол 200 МБ.

## Приложение A. Полный список находок агентов-ревьюеров (175 после дедупликации)

Статус верификации: ✔ подтверждено двумя независимыми скептиками, ⚑ мнения разошлись, ✗ опровергнуто, ◻ верификация не проводилась (docs/ux/maintainability/info не верифицировались намеренно; часть остальных не успела из-за лимита сессии).

| # | Sev | Кат. | Ст. | Область | Находка | Место |
|---|---|---|---|---|---|---|
| 1 | high | spec-drift | ✔ | cli-client | M6 `--idempotency-key` is admitted by the CLI and dispatcher but the frame serializer throws, so daemon-mode use ends in INTERNAL exit 1 | `src/proto/frame.cpp:299` |
| 2 | high | robustness | ✔ | daemon-infra | Accept loop exits permanently on EMFILE/ENFILE/ENOMEM, leaving a zombie daemon that holds the lock and socket but serves nothing | `src/daemon/server.cpp:572` |
| 3 | high | correctness | ✔ | safety-kernel | M1 logout-audit preflight rejects every schema_version 2 record, so after the first M3/M6 write every logout-preflighted command fails AUDIT_UNAVAILABLE | `src/daemon/logout_audit.cpp:353` |
| 4 | high | correctness | ✔ | read-path | chats pagination silently drops the tail of the dialog list after loadChats returns 404 | `src/daemon/chats_commands.cpp:423` |
| 5 | high | correctness | ✔ | read-path | Resolver title/username domain is truncated to the first `prefix_limit` chats whenever the list is already fully loaded | `src/daemon/resolver.cpp:946` |
| 6 | high | correctness | ✔ | read-path | unread returns a truncated result on a warm daemon for the same reason | `src/daemon/chats_commands.cpp:746` |
| 7 | high | correctness | ✔ | read-path | Per-chat search rejects the continuation marker that pinned tdlib always returns, so `search --chat` fails on any non-empty result | `src/daemon/m2_read_commands.cpp:907` |
| 8 | high | correctness | ✔ | accounts-auth | account remove always fails with LOCAL_CLEANUP_FAILED/mount_boundary on macOS (and pre-5.8 Linux) because mount identity is Linux-statx-only | `src/daemon/removal_filesystem.cpp:114` |
| 9 | high | correctness | ◻ | safety-kernel | Append-permit spool holds are re-minted from audit history and never released, so rotation pins every segment that ever held a completed spool group and can reach a permanent capacity_exhausted | `src/daemon/account_audit.cpp:4291` |
| 10 | high | performance | ◻ | safety-kernel | Audit inspection is quadratic: every intent triggers a JSON re-parse of all prior audit bytes, and inspection runs on every checkpoint/outcome append | `src/daemon/account_audit.cpp:4127` |
| 11 | high | performance | ◻ | streaming | Worker delivers at most one item per 2 ms tick, so bursts overflow the queue even with an idle sink | `src/daemon/stream_subscription.cpp:436` |
| 12 | high | build-ci | ◻ | build-release | CI workflow is manual-dispatch only: no push/PR run gates merges, contradicting REVIEW.md §4 and DESIGN §13 | `.github/workflows/ci.yml:3` |
| 13 | high | build-ci | ◻ | build-release | Linux release recipe's ctest step cannot pass: only `tgcli_unit_tests` is built while ctest runs every registered test, and git-checkout-only source-contract tests run against an extracted archive | `scripts/release/build-linux-musl.sh:407` |
| 14 | medium | robustness | ✔ | cli-client | A spawned daemon that fails at startup is undetectable: every command blocks for the full 60 s and reports only 'timed out waiting for daemon socket' | `src/cli/client.cpp:586` |
| 15 | medium | spec-drift | ✔ | cli-client | `daemon status` reports a starting daemon (lock held, endpoints not yet published) as DAEMON_CONTROL_FAILED/`surface_invalid` exit 1 | `src/cli/client.cpp:1658` |
| 16 | medium | robustness | ✔ | cli-client | Non-stream Result stdout writes are unchecked and never flushed/verified, so a failed stdout write still exits 0 | `src/cli/client.cpp:183` |
| 17 | medium | correctness | ✔ | daemon-infra | Same-connection admission release races the terminal-visible flag, so a sequential client can be rejected with 'connection already has an active request' | `src/daemon/server.cpp:637` |
| 18 | medium | spec-drift | ✔ | daemon-infra | DESIGN.md says the daemon holds the whole-file exclusive flock for its lifetime; the implementation (and its tests) release it right after publishing the record | `src/common/daemon_lock.cpp:586` |
| 19 | medium | robustness | ✔ | daemon-infra | ensure_private_tree enforces 0700 on any ancestor whose name contains '/tgcli', so a user or directory named tgcli* cannot start the daemon | `src/daemon/daemon_run.cpp:131` |
| 20 | medium | robustness | ✔ | daemon-infra | *_cmd hooks inherit the daemon's blocked SIGTERM/SIGINT/SIGPIPE mask across fork/execve | `src/common/secret_hook.cpp:300` |
| 21 | medium | correctness | ✔ | read-path | `--from @Username` with different letter case than the stored username fails with INTERNAL instead of resolving | `src/daemon/resolver.cpp:513` |
| 22 | medium | correctness | ✔ | files-media | DownloadEventQueue subscribes before its mutex/queue members are constructed (data race) | `src/daemon/download_commands.cpp:56` |
| 23 | medium | spec-drift | ✔ | files-media | Pass-1 post-read parent-edge disappearance is reported as NOT_FOUND/missing, spec requires INPUT_CHANGED | `src/daemon/file_spool.cpp:572` |
| 24 | medium | test-policy | ✔ | x-spec-conformance | No contract test exercises an M6 mutation with --idempotency-key, and the only protocol test pins the contradicting 17-operation allowlist | `tests/frame_test.cpp:298` |
| 25 | medium | security | ✔ | x-security | Chat title is interpolated raw into the destructive confirmation prompt and written unfiltered to the TTY | `src/daemon/write_commands.cpp:1265` |
| 26 | medium | spec-drift | ⚑ | cli-client | `--timeout` does not bound client-side connect/spawn/handshake/replacement for ordinary commands (fixed 60 s), unlike `daemon status\|stop\|restart` | `src/cli/client.cpp:1833` |
| 27 | medium | robustness | ✗ | core-td | Receive thread parks without deadline in handle_closed; shutdown join can hang past the 30 s bound | `src/core/td_client.cpp:1948` |
| 28 | medium | spec-drift | ◻ | safety-kernel | Client cancellation observed after dispatch discards a confirmed mutation proof: no mutation_confirmed checkpoint, no outcome, keyed entry left pending | `src/daemon/write_kernel.cpp:1042` |
| 29 | medium | correctness | ◻ | safety-kernel | M1 logout rotation unlinks and shifts audit segments without consulting idempotency pins or spool holds | `src/daemon/logout_audit.cpp:116` |
| 30 | medium | spec-drift | ◻ | write-path | chat set-photo idempotency fingerprint hashes device/inode/mtime/ctime instead of the normalized caller request | `src/daemon/m6_write_commands.cpp:735` |
| 31 | medium | robustness | ⚑ | read-path | Global search enforces a strict (date, chat_id, message_id) order that tdlib does not guarantee, turning legitimate same-second hits into INTERNAL | `src/daemon/m2_read_commands.cpp:888` |
| 32 | medium | spec-drift | ✗ | read-path | `read`, `history` and `unread` bypass the removal/logout recovery preflights the spec applies to every M2 command | `src/daemon/commands.cpp:56` |
| 33 | medium | test-policy | ◻ | read-path | Scripted-fake fixtures encode tdlib-contradicting list and marker semantics, so the suite cannot catch the real pagination defects | `tests/m2_read_commands_test.cpp:831` |
| 34 | medium | spec-drift | ◻ | streaming | wait-for --after scan is effectively capped at ~1,023 messages by the per-key item charge | `src/daemon/stream_wait_scanner.cpp:148` |
| 35 | medium | performance | ◻ | streaming | StreamService construction eagerly zero-fills >100 MiB per daemon (and per --no-daemon stream run) | `src/daemon/stream_storage.cpp:668` |
| 36 | medium | ux | ◻ | streaming | Sticky metadata failure is reported as a bare INTERNAL and its diagnostics are never surfaced anywhere | `src/daemon/stream_commands.cpp:185` |
| 37 | medium | robustness | ◻ | raw | raw audit log has hard 64 MiB / 262,144-record caps, no rotation, and is fully re-parsed on every write-tier call; once full every raw write fails permanently with AUDIT_INCOMPLETE | `src/daemon/raw_audit_log.cpp:143` |
| 38 | medium | robustness | ◻ | raw | audit_mutex_ is a plain std::mutex held across the TD network wait; waiters ignore their own deadline/cancellation and a request that times out while queued is sealed as a possible mutation although it was never sent | `src/daemon/raw_commands.cpp:450` |
| 39 | medium | spec-drift | ◻ | accounts-auth | TTY fallback after an api_id_cmd/api_hash_cmd runner failure prompts for both app fields and persists them, silently deleting the *_cmd hooks from config.toml | `src/daemon/login_commands.cpp:1048` |
| 40 | medium | spec-drift | ◻ | accounts-auth | Removal remote proof fails immediately with state_unproven on logging_out/closing instead of waiting for the in-progress close | `src/daemon/account_removal_remote.cpp:637` |
| 41 | medium | ux | ◻ | files-media | Download source-path walk failures are reported as an invalid DESTINATION path | `src/daemon/download_filesystem.cpp:354` |
| 42 | medium | ux | ◻ | files-media | A symlink anywhere in the account-state path disables every real write with an unactionable account-global error | `src/daemon/file_spool.cpp:1004` |
| 43 | medium | correctness | ◻ | build-release | Linker-map provenance evidence describes the test binary, not the shipped `tgcli` | `scripts/release/build-linux-musl.sh:389` |
| 44 | medium | spec-drift | ◻ | build-release | Release archives ship a hard-coded 7-file schema subset instead of the three catalogs plus referenced union that DESIGN promises, and the verifier never derives the set or runs `schema` discovery | `.github/workflows/release.yml:368` |
| 45 | medium | build-ci | ◻ | build-release | `scripts/build-tdlib.sh` uses GNU-only `cp --parents -t` and `install -D` despite explicit macOS branches, so the documented prefix build fails on stock macOS | `scripts/build-tdlib.sh:76` |
| 46 | medium | docs | ◻ | build-release | Dev-loop configure requires `TDLIB_SRC` (the pinned TDLib checkout) but nothing in README/DESIGN/CLAUDE.md/docs mentions it | `CMakePresets.json:13` |
| 47 | medium | test-policy | ◻ | tests-policy | Half of the golden renderer inputs are hand-written JSON never validated against the result schema | `tests/render_test.cpp:30` |
| 48 | medium | docs | ◻ | docs-spec | 'Independently accepted' raw policy is a self-asserted flag with no reviewer, date or record | `DESIGN.md:536` |
| 49 | medium | docs | ◻ | docs-spec | The safety-critical §4.5 write contract is written in a Russian/English mix | `DESIGN.md:1751` |
| 50 | medium | maintainability | ◻ | docs-spec | DESIGN.md's density makes it unusable as a working reference: 900-word paragraphs, operand-less §4 table, live schemas filed under 'future/' | `DESIGN.md:5814` |
| 51 | medium | docs | ◻ | x-spec-conformance | Public command registry under-declares accepted, spec-documented global options for daemon, doctor and account remove, so generated completions omit them | `docs/commands/public-command-registry.json:9` |
| 52 | medium | ux | ◻ | x-ux-ergonomics | `tgcli version` auto-spawns a long-lived per-account daemon and TDLib client | `src/main.cpp:2660` |
| 53 | medium | ux | ◻ | x-ux-ergonomics | Subcommand `--help` omits every global option, including the write-grant and dry-run flags | `src/main.cpp:2004` |
| 54 | medium | ux | ◻ | x-ux-ergonomics | Everyday `search` (and chat info/members, download, all M6 verbs) have no human renderer; TTY output is pretty-printed JSON | `src/cli/render.cpp:690` |
| 55 | medium | ux | ◻ | x-ux-ergonomics | `chats`/`unread` human output is ~16 lines per chat; M1/M3/M2 renderers use three different styles | `src/cli/render.cpp:300` |
| 56 | medium | ux | ◻ | x-ux-ergonomics | Curated message objects carry no sender name, reply target, forward origin or media metadata, and `--full` is rejected | `docs/schemas/read.result.schema.json:59` |
| 57 | medium | ux | ◻ | x-ux-ergonomics | `msg forward` requires strictly increasing ids while `read`/`chats` emit newest-first (descending) ids | `src/main.cpp:1427` |
| 58 | medium | ux | ◻ | x-ux-ergonomics | CLI parse errors discard which argument/token was wrong (`"argument": null`) | `src/main.cpp:242` |
| 59 | medium | ux | ◻ | x-ux-ergonomics | Denial and confirmation errors do not name the remedy | `src/daemon/write_commands.cpp:1337` |
| 60 | low | spec-drift | ✔ | cli-client | Binary-mismatch (same protocol) stop has no frozen-control fallback; a rejected v3 stop burns the whole deadline | `src/cli/client.cpp:1015` |
| 61 | low | robustness | ✔ | cli-client | Daemonization leaves inherited fds >= 3 open and keeps the invoking shell's cwd in the long-lived daemon | `src/cli/client.cpp:500` |
| 62 | low | spec-drift | ✔ | core-td | Query-1 Closed response after an accepted update finalizes the generation but never replaces it (spec says such a response must be ignored for state) | `src/core/td_client.cpp:1730` |
| 63 | low | robustness | ✔ | core-td | Receive loop has no exception barrier; any throw from a subscriber, observer factory or converter terminates the daemon | `src/core/td_client.cpp:1633` |
| 64 | low | correctness | ✔ | daemon-infra | sd_notify emulation sends a wrong-length abstract-namespace address when NOTIFY_SOCKET starts with '@' | `src/daemon/daemon_run.cpp:113` |
| 65 | low | robustness | ✔ | daemon-infra | Per-frame 5-second write stall aborts long-lived stream connections to a slow consumer | `src/daemon/server.cpp:55` |
| 66 | low | robustness | ✔ | read-path | chat info fails INTERNAL when the chat's last_message cannot be converted even though last_message is not part of its output | `src/daemon/m2_read_commands.cpp:996` |
| 67 | low | security | ✔ | accounts-auth | Moved-from SSO secret buffer is not wiped in secret_hook::run_impl | `src/common/secret_hook.cpp:427` |
| 68 | low | spec-drift | ✔ | x-spec-conformance | TGCLI_ALLOW_WRITE values other than 0/1 are rejected with USAGE/invalid_environment, which DESIGN §9 does not specify | `src/main.cpp:2571` |
| 69 | low | ux | ◻ | cli-client | `tgcli version` requires a configured account; a fresh install gets ACCOUNT_NOT_FOUND exit 4 | `src/cli/routing.cpp:28` |
| 70 | low | ux | ◻ | cli-client | While a TTY challenge prompt is open the client ignores the socket, so an already-expired request leaves the user at a dead prompt | `src/cli/prompt.cpp:247` |
| 71 | low | maintainability | ◻ | cli-client | `report_fatal` emits unescaped exception text inside a JSON error object | `src/main.cpp:52` |
| 72 | low | performance | ◻ | cli-client | `FrameReader::read_line_impl` rescans, copies and wipes the whole buffer for every line | `src/proto/frame_io.cpp:140` |
| 73 | low | security | ⚑ | core-td | Short authentication secrets survive in moved-from constructor temporaries and in unwiped native objects on synchronous send failure | `src/core/td_runtime.cpp:328` |
| 74 | low | robustness | ✗ | core-td | TdPreparedWrite/TdSendLease carry std::unique_lock<std::mutex> that may be released on a different thread than the one that locked | `src/core/td_client.cpp:714` |
| 75 | low | maintainability | ◻ | core-td | Dead `raw_path` parameter in TdClient::Impl::send | `src/core/td_client.cpp:224` |
| 76 | low | maintainability | ◻ | core-td | Lease-less write entry points remain on the public TdClient surface with no production caller | `src/core/td_client.hpp:365` |
| 77 | low | maintainability | ◻ | core-td | Duplicate UTF-8 validator in td_runtime.cpp shadows common::valid_utf8 | `src/core/td_runtime.cpp:449` |
| 78 | low | ux | ◻ | core-td | close() timeout warning is emitted as plain text even in JSON-diagnostics mode | `src/core/td_client.cpp:1307` |
| 79 | low | maintainability | ◻ | daemon-infra | Dispatcher swallows handler exception text entirely; operators get only 'command handler failed' with no stderr diagnostic | `src/daemon/dispatch.cpp:492` |
| 80 | low | docs | ◻ | daemon-infra | DESIGN.md §4.6.1 'verified current constraints' cites stale server.cpp/request_session.cpp line ranges and claims item writes ignore the write result, which the current code contradicts | `DESIGN.md:3576` |
| 81 | low | spec-drift | ◻ | safety-kernel | Config CAS is skipped for request-sourced authority although the spec performs it on every miss | `src/daemon/write_kernel.cpp:698` |
| 82 | low | spec-drift | ◻ | safety-kernel | Idempotency entry created_at is sampled at commit-epoch acquisition, not immediately before entry construction | `src/daemon/write_kernel.cpp:795` |
| 83 | low | robustness | ◻ | safety-kernel | M1 and v2 audit inspectors disagree on duplicate-key v1 records | `src/daemon/logout_audit.cpp:535` |
| 84 | low | maintainability | ◻ | safety-kernel | Pre-intent hook exceptions are swallowed into Rejected-with-no-terminal, losing the diagnostic | `src/daemon/write_kernel.cpp:522` |
| 85 | low | robustness | ◻ | write-path | M3 dispatch admission revalidates only Ready state, not the bound principal/generation | `src/daemon/write_commands.cpp:1835` |
| 86 | low | spec-drift | ◻ | write-path | Pre-dispatch client cancellation is audited as DAEMON_SHUTDOWN | `src/daemon/write_kernel.cpp:957` |
| 87 | low | correctness | ◻ | write-path | msg delete dispatch fall-through emits NOT_AUTHED with state "ready" | `src/daemon/write_commands.cpp:3936` |
| 88 | low | spec-drift | ◻ | write-path | RFC3339 schedule parser rejects valid lowercase 't'/'z' and leap second 60 | `src/daemon/write_domain.cpp:58` |
| 89 | low | spec-drift | ◻ | write-path | Negative message ids accepted for --reply-to, msg delete and msg forward | `src/daemon/write_commands.cpp:481` |
| 90 | low | maintainability | ◻ | write-path | Second copy of the FLOOD_WAIT retry-after parser in m6_commands.cpp | `src/daemon/m6_commands.cpp:83` |
| 91 | low | robustness | ◻ | write-path | catch(...) in the kernel converts hook exceptions into a terminal-less rejection with no diagnostic | `src/daemon/write_kernel.cpp:629` |
| 92 | low | maintainability | ◻ | write-path | PreparedM6Mutation::fingerprint_payload is never used for the fingerprint | `src/daemon/m6_write_commands.cpp:78` |
| 93 | low | performance | ◻ | read-path | Since cutoff anchor for topic reads is derived chat-wide and may never appear in topic history, so the scan runs to the beginning of the topic | `src/daemon/read_commands.cpp:558` |
| 94 | low | robustness | ⚑ | read-path | Saved search continuation has no non-advancing marker guard and can loop forever on a repeated next_from_message_id | `src/daemon/saved_commands.cpp:531` |
| 95 | low | correctness | ◻ | streaming | terminal_snapshot can observe the transient Claiming state and turn a real terminal into INTERNAL 'stream activation failed' | `src/daemon/stream_ingress.cpp:1310` |
| 96 | low | robustness | ◻ | streaming | catch(...) in deliver_item/deliver_terminal converts pre-write internal failures into a silent disconnect | `src/daemon/stream_subscription.cpp:610` |
| 97 | low | robustness | ◻ | streaming | wait_for_publication projection mismatch returns without claiming a terminal, leaving wait-for to hang | `src/daemon/stream_wait_scanner.cpp:318` |
| 98 | low | performance | ◻ | streaming | Per-update O(65,536) table scans and whole-arena compaction on the TDLib receive thread | `src/daemon/stream_storage.cpp:1703` |
| 99 | low | ux | ◻ | raw | getChat preflight reports every failure (TD error, chat not found, id mismatch, unknown type) as DENIED/secret_chat_unsupported | `src/daemon/raw_commands.cpp:376` |
| 100 | low | correctness | ◻ | raw | A TD `error` reply whose message is not valid UTF-8 produces a malformed checkpoint with response_type "error", which the audit validator rejects, turning INTERNAL/unexpected_response into AUDIT_INCOMPLETE plus a dangling open invocation | `src/daemon/raw_contract.cpp:1534` |
| 101 | low | ux | ◻ | raw | Destructive raw confirmation shows only `raw <function> sha256:<hash>` and is requested before audit recovery, so the operator confirms blind and may confirm an action that then is not executed | `src/daemon/raw_commands.cpp:432` |
| 102 | low | docs | ◻ | raw | raw-audit-v3.jsonl is a second persistent audit store that neither DESIGN.md nor the CLAUDE.md persistent-state invariant enumerates | `src/daemon/raw_audit_log.cpp:23` |
| 103 | low | spec-drift | ◻ | accounts-auth | login restarts the TDLib generation on every deadline expiry, not only when an auth query is in flight | `src/daemon/login_commands.cpp:750` |
| 104 | low | spec-drift | ◻ | accounts-auth | account remove confirmation challenge always carries null client_generation/auth_sequence even with a live auth client | `src/daemon/account_removal.cpp:291` |
| 105 | low | correctness | ◻ | accounts-auth | Three divergent retry_after parsers; the logout one takes the first digit run anywhere in the TDLib message | `src/daemon/logout_commands.cpp:149` |
| 106 | low | robustness | ◻ | accounts-auth | AccountRemovalCoordinator::remove serializes on a deadline-blind std::unique_lock | `src/daemon/account_removal.cpp:233` |
| 107 | low | ux | ◻ | accounts-auth | Recovery retry after config_removed reports WRITE_DENIED reason invalid_config_grant for a simply absent account entry | `src/daemon/account_removal.cpp:267` |
| 108 | low | robustness | ◻ | files-media | fchmodat(AT_SYMLINK_NOFOLLOW) makes spool creation fail on glibc < 2.32 and is redundant | `src/daemon/file_spool.cpp:1042` |
| 109 | low | robustness | ◻ | files-media | Temp-name suffix (53 bytes) makes legal 203-255 byte leaves fail with open_failed | `src/daemon/download_filesystem.cpp:384` |
| 110 | low | robustness | ◻ | files-media | HOME unset yields double-slash XDG fallbacks that the bootstrap path-identity check rejects | `src/common/paths.cpp:126` |
| 111 | low | ux | ◻ | files-media | Read I/O errors on the TD source are reported as source_changed | `src/daemon/download_filesystem.cpp:407` |
| 112 | low | spec-drift | ◻ | files-media | Unparseable -O/TGCLI_MEDIA_DIR reports the cwd as the offending path | `src/daemon/download_filesystem.cpp:313` |
| 113 | low | robustness | ◻ | files-media | A malformed updateFile for an unrelated file id aborts the download as INTERNAL | `src/daemon/download_commands.cpp:78` |
| 114 | low | build-ci | ◻ | build-release | Declared Python minimum (3.9) is below what the lock/RE2 verifiers need: PEP 604 unions without `from __future__ import annotations` raise TypeError at import | `CMakeLists.txt:21` |
| 115 | low | test-policy | ◻ | build-release | `tdlib-session-source-contract` ctest never inspects the pinned TDLib checkout; it only compares the contract JSON with constants hard-coded in the verifier | `tests/CMakeLists.txt:273` |
| 116 | low | build-ci | ◻ | build-release | clang-format and clang-tidy CI globs skip `tests/*.hpp` and `tests/support/*`, including the shared scripted TD fake | `.github/workflows/ci.yml:253` |
| 117 | low | robustness | ◻ | build-release | systemd user unit sandboxing options depend on unprivileged user namespaces; the failure mode (226/NAMESPACE restart loop) is undocumented | `packaging/systemd/tgcli@.service:16` |
| 118 | low | build-ci | ◻ | build-release | Completion/asset ctests spawn `node` with no CMake-time presence check, including inside the pinned release container | `tests/CMakeLists.txt:234` |
| 119 | low | docs | ◻ | build-release | Installed `tgcli(1)` man page documents no command list, options or exit codes | `docs/man/tgcli.1:4` |
| 120 | low | test-policy | ◻ | tests-policy | TSan exclusion of real-tdlib tests depends on a hand-applied [tdlib] tag with no mechanical check | `tests/CMakeLists.txt:131` |
| 121 | low | robustness | ◻ | tests-policy | Tight wall-clock upper bounds in tests will be flaky on sanitizer CI runners | `tests/account_commands_test.cpp:483` |
| 122 | low | test-policy | ◻ | tests-policy | Shared NOT_AUTHED / BOT_UNSUPPORTED semantics are re-asserted across many per-command files | `tests/write_commands_test.cpp:1` |
| 123 | low | test-policy | ◻ | tests-policy | No golden for the `doctor` human renderer | `src/cli/render.cpp:585` |
| 124 | low | spec-drift | ◻ | docs-spec | Registry/completions omit --allow-write, --dry-run, --timeout, --account for `account remove` although the CLI and DESIGN §6 define them | `docs/commands/public-command-registry.json:28` |
| 125 | low | docs | ◻ | docs-spec | §5 calls `schema` the 'sole' manifest exception while §4.10.2 makes `completion` a second one | `DESIGN.md:7250` |
| 126 | low | docs | ◻ | docs-spec | DESIGN.md header says 'pre-release development' while README says 'v1.0.0 release candidate, contract frozen' | `DESIGN.md:12` |
| 127 | low | test-policy | ◻ | docs-spec | docs/schemas/future/ duplicates nine active schemas with no test enforcing the mandated byte identity | `DESIGN.md:7176` |
| 128 | low | ux | ◻ | docs-spec | README has no build, install, configure or login instructions | `README.md:1` |
| 129 | low | docs | ◻ | docs-spec | test-DC workflow step is labelled 'M1 authentication and M2 chats smoke' but runs M3–M6 flows | `.github/workflows/test-dc.yml:69` |
| 130 | low | build-ci | ◻ | docs-spec | Homebrew `test do` invokes `tgcli --json version`, which per spec round-trips through an auto-spawned daemon | `packaging/homebrew/tgcli.rb:23` |
| 131 | low | docs | ◻ | x-spec-conformance | §4 command table lists `--for` for `chat unmute`, which §4.5 forbids and the CLI does not accept | `DESIGN.md:196` |
| 132 | low | ux | ◻ | x-security | TTY-ness is decided by stdin alone, so a prompt can be emitted to a non-terminal stderr and block until the deadline | `src/main.cpp:207` |
| 133 | low | docs | ◻ | x-ux-ergonomics | Closed-enumeration options and timestamp/type grammars are undocumented in `--help` and in their USAGE errors | `src/main.cpp:2301` |
| 134 | low | ux | ◻ | x-ux-ergonomics | M6 destructive and raw confirmations ask the human to approve a JSON dump or a SHA-256 digest | `src/daemon/m6_write_commands.cpp:698` |
| 135 | low | ux | ◻ | x-ux-ergonomics | Page-size and pagination flags are inconsistent across commands and cursors pin the page size | `src/main.cpp:1540` |
| 136 | info | maintainability | ◻ | cli-client | The CLI11 `--bot-token` option on `login` is dead code: argv pre-scan already rejects every spelling | `src/main.cpp:2050` |
| 137 | info | robustness | ◻ | cli-client | `exchange` does not correlate frame ids with the request and trusts the daemon's `exit_code` verbatim | `src/cli/client.cpp:1223` |
| 138 | info | docs | ◻ | core-td | close()'s 30 s 'shut down anyway' promise is not the real bound: ClientManager destruction still blocks on TDLib close | `src/core/td_runtime.cpp:4471` |
| 139 | info | maintainability | ◻ | core-td | daemon/raw_contract.hpp pulls a tdlib generated-type header into a project header | `src/daemon/raw_contract.hpp:15` |
| 140 | info | ux | ◻ | daemon-infra | With an invalid config and no last-good snapshot, `daemon stop` over the socket is refused CONFIG_INVALID; only signals can stop the daemon | `src/daemon/server.cpp:819` |
| 141 | info | maintainability | ◻ | safety-kernel | The TD chokepoint does not carry the write-grant decision; each handler must remember to call authorize() | `src/core/td_client.cpp:658` |
| 142 | info | maintainability | ◻ | safety-kernel | v1 and v2 timestamp validators accept different RFC 3339 subsets | `src/daemon/destructive_contract.cpp:116` |
| 143 | info | docs | ◻ | write-path | M6 audit `arguments` replicate the resolved plan instead of the normalized caller request | `src/daemon/m6_write_commands.cpp:976` |
| 144 | info | docs | ◻ | write-path | §4.9.8 TIMEOUT details row under-describes the shape the code and schema use | `DESIGN.md:6785` |
| 145 | info | maintainability | ◻ | write-path | Dead/unreachable idempotency string 'not_created' in M6 challenge-timeout and photo pass-1 timeout terminals | `src/daemon/m6_write_commands.cpp:709` |
| 146 | info | maintainability | ◻ | write-path | msg react planner issues getMessageProperties but never uses the result | `src/daemon/write_commands.cpp:2733` |
| 147 | info | ux | ◻ | read-path | Write-title rejection candidates always report is_bot=false and empty usernames | `src/daemon/resolver.cpp:60` |
| 148 | info | ux | ◻ | read-path | Global search always emits a cursor after a non-empty final page, producing a trailing empty continuation | `src/daemon/m2_read_commands.cpp:930` |
| 149 | info | maintainability | ◻ | streaming | StreamService::claim_shutdown is dead code; shutdown is claimed per session instead | `src/daemon/stream_service.cpp:532` |
| 150 | info | spec-drift | ◻ | streaming | PublisherGuard silently skips the callback when the publisher count is nonzero, which the spec forbids | `src/daemon/stream_ingress.cpp:426` |
| 151 | info | maintainability | ◻ | streaming | Second, heap-based metadata fold (StreamGenerationState) ships in production source but is test-only | `src/daemon/stream_metadata.cpp:284` |
| 152 | info | robustness | ◻ | streaming | A frozen 'new' candidate whose entity never arrives stalls all admissions and then fails the generation | `src/daemon/stream_storage.cpp:1507` |
| 153 | info | performance | ◻ | streaming | Per-slot ring storage (8 MiB + 64 KiB) is allocated on first use and retained for the daemon lifetime | `src/daemon/stream_ingress.cpp:905` |
| 154 | info | maintainability | ◻ | raw | Runtime policy-digest check compares two compile-time string literals; it cannot detect drift between the policy JSON and the generated C++ table | `src/daemon/raw_contract.cpp:1355` |
| 155 | info | performance | ◻ | raw | constructor_by_id is a linear scan over 3118 entries invoked for every nested object during response canonicalization | `src/daemon/raw_contract.cpp:557` |
| 156 | info | security | ◻ | raw | setChatMessageAutoDeleteTime is admitted as Write although it configures ongoing deletion of chat content for all members | `scripts/generate_raw_policy.py:117` |
| 157 | info | docs | ◻ | accounts-auth | Command descriptors have no AuthBootstrap tier; login is registered as Tier::Read while the spec says handlers declare AuthBootstrap | `src/daemon/login_commands.cpp:1575` |
| 158 | info | ux | ◻ | accounts-auth | me and logout classify the same non-ready state with different not_authed_reason values | `src/daemon/login_commands.cpp:1518` |
| 159 | info | performance | ◻ | files-media | Spool pass 2 re-reads and re-hashes the whole file a third time under the commit epoch | `src/daemon/file_spool.cpp:1381` |
| 160 | info | ux | ◻ | files-media | renameat2(RENAME_NOREPLACE) unsupported filesystems surface as write_failed with no hint | `src/daemon/download_filesystem.cpp:275` |
| 161 | info | spec-drift | ◻ | files-media | download '..' resolution differs from the spool contract | `src/daemon/download_filesystem.cpp:196` |
| 162 | info | ux | ◻ | files-media | Cancelled or timed-out downloads keep consuming disk in the TD cache with no user control | `src/daemon/download_commands.cpp:339` |
| 163 | info | maintainability | ◻ | build-release | CI contract and packaging tests mirror implementation text byte-for-byte | `tests/test_ci_portability_contract.py:204` |
| 164 | info | build-ci | ◻ | build-release | CI and test-DC workflows use mutable `@v4` action tags while release.yml pins SHAs | `.github/workflows/ci.yml:86` |
| 165 | info | build-ci | ◻ | build-release | Release prefetch depends on byte-stable GitHub commit archives, which the lock itself notes are not guaranteed | `release/dependencies.lock.json:6` |
| 166 | info | spec-drift | ◻ | build-release | DESIGN §13 still says the release job is 'planned' | `DESIGN.md:9324` |
| 167 | info | spec-drift | ◻ | tests-policy | td_api include gate is broader than the CLAUDE.md invariant it enforces | `scripts/verify_td_api_source_boundary.py:22` |
| 168 | info | docs | ◻ | tests-policy | Test-DC workflow job name and DESIGN wording understate what the nightly actually runs | `.github/workflows/test-dc.yml:16` |
| 169 | info | test-policy | ◻ | tests-policy | Descriptor-field assertions through the fake pin constants the fake writes itself | `tests/write_commands_test.cpp:2700` |
| 170 | info | robustness | ◻ | tests-policy | catch(...) sites that swallow hook failures without diagnostics | `src/daemon/write_kernel.cpp:1081` |
| 171 | info | maintainability | ◻ | tests-policy | Many tests hard-code /tmp instead of temp_directory_path, defeating TMPDIR isolation | `tests/write_commands_test.cpp:48` |
| 172 | info | docs | ◻ | docs-spec | §15 still lists 'chat create in v1 scope?' as open at release-candidate status | `DESIGN.md:9367` |
| 173 | info | docs | ◻ | docs-spec | Registry describes `msg forward` positionals as opaque 'arg...' while DESIGN gives `<from> <id>... <to>` | `docs/commands/public-command-registry.json:111` |
| 174 | info | docs | ◻ | x-spec-conformance | Destructive confirmation prompt wording differs from the §6 example | `src/daemon/write_commands.cpp:1301` |
| 175 | info | security | ◻ | x-security | `me`/`login` and `resolve` human output print Telegram-supplied names and usernames without escaping | `src/cli/render.cpp:152` |

Итого: {'high': 13, 'medium': 46, 'low': 76, 'info': 40}; статусы: {'confirmed': 29, 'unverified': 139, 'disputed': 4, 'refuted': 3}.
