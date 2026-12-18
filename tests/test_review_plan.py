import pytest

from scripts.review_plan import assign, check_refs, section_ranges


def test_primary_owner_includes_tests_and_assets():
    files = ["src/core/chat.cpp", "tests/chat_test.cpp", "docs/schemas/chat.json"]
    scopes = {
        "01": {"name": "Chat", "stems": "chat"},
        "02": {"name": "Schemas", "paths": "docs/schemas/*"},
    }
    assert assign(files, scopes) == {"01": files[:2], "02": files[2:]}


@pytest.mark.parametrize(
    ("pattern", "reason"),
    [("other", "unused"), ("chat", "expected one owner"), ("", "empty scope")],
)
def test_stale_or_overlapping_scope(pattern, reason):
    scopes = {
        "01": {"name": "Chat", "stems": "chat"},
        "02": {"name": "Extra", "stems": pattern},
    }
    with pytest.raises(ValueError, match=reason):
        assign(["src/chat.cpp"], scopes)


def test_new_source_needs_owner():
    with pytest.raises(ValueError, match="src/new.cpp"):
        assign(["src/new.cpp"], {})


def test_sections_follow_ids_across_renumbering():
    text = '# Title\n## 8. Chat\n<a id="chat"></a>\n#### Subtopic\n## 9. Files\n<a id="files"></a>\nBody'
    sections = {"files": ["D2", "S02"], "chat": ["D1", "S01"]}
    assert section_ranges(text, sections) == [("chat", 1, 4), ("files", 5, 7)]
    for extra in [
        "## New",
        '### 9.1 More\n<a id="files"></a>',
        '## New\n<a id="new"></a>',
    ]:
        with pytest.raises(ValueError, match="DESIGN.md"):
            section_ranges(text + "\n" + extra, sections)


@pytest.mark.parametrize("target", ["missing.md", "DESIGN.md#missing"])
def test_broken_instruction_link(target):
    docs = {"REVIEW_CYCLE.md": f"[contract]({target})"}
    with pytest.raises(ValueError, match=target):
        check_refs(docs, ["DESIGN.md"], {}, {})
