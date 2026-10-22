"""Authenticate extracted TDLib sources in the offline release build."""

import os
from pathlib import Path

from release.archive_tool import source_tree_sha256

GENERATED_TREE_SHA256 = (
    "5999031e3cbfe0ebbd95f88b152fe2724df7042beb9e74843feb65b02ca6588d"
)


def verify_release_archive(source: Path) -> bool:
    if os.environ.get("TGCLI_RELEASE_ARCHIVE_MODE") != "1":
        return False
    if (source / ".git").exists() or (source / ".git").is_symlink():
        return False
    if source_tree_sha256(source) != GENERATED_TREE_SHA256:
        raise ValueError("TDLib generated archive tree differs from the accepted pin")
    return True
