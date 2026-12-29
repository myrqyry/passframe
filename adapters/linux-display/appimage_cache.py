"""Verified stock AppImage extraction reuse; no automatic deletion of old evidence."""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import tempfile
from dataclasses import dataclass

MAX_ENTRIES = 2


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def tree_digest(tree):
    if tree.is_symlink() or not tree.is_dir():
        raise RuntimeError("Invalid AppImage cache tree")
    root = tree.resolve(strict=True)
    h = hashlib.sha256()
    for path in sorted(tree.rglob("*")):
        info = path.lstat()
        mode = info.st_mode
        if stat.S_ISLNK(mode):
            target = os.readlink(path)
            if os.path.isabs(target) or not path.resolve(strict=True).is_relative_to(root):
                raise RuntimeError("AppImage cache symlink escapes tree")
            payload = target
        elif stat.S_ISREG(mode):
            payload = digest(path)
        elif stat.S_ISDIR(mode):
            payload = ""
        else:
            raise RuntimeError("Unsupported AppImage cache file type")
        h.update(json.dumps([str(path.relative_to(tree)), mode, payload],
                            ensure_ascii=True).encode("ascii") + b"\n")
    return h.hexdigest()


def extract_appimage(app, target, log):
    offset = subprocess.check_output([str(app), "--appimage-offset"],
                                     text=True, timeout=8).strip()
    if not re.fullmatch(r"\d+", offset):
        raise ValueError("Invalid AppImage offset")
    with log.open("wb") as stream:
        subprocess.run(["unsquashfs", "-processors", "2", "-quiet", "-no-progress",
                        "-o", offset, "-d", str(target), str(app)],
                       stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=45)


@dataclass(frozen=True)
class CachedAppImage:
    tree: Path
    source_sha256: str
    tree_sha256: str
    hit: bool


def default_cache():
    base = Path(os.environ.get("XDG_CACHE_HOME") or Path.home()/".cache")
    if not base.is_absolute():
        raise ValueError("XDG_CACHE_HOME must be absolute")
    return base/"appbridge/appimages"


def prepare_appimage(app, cache, log):
    """Serialize writers, publish atomically, validate every hit. No eviction
    while a surviving sandbox might still hold a cache tree."""
    cache.mkdir(parents=True, exist_ok=True, mode=0o700)
    if cache.is_symlink() or cache.resolve() != cache.absolute():
        raise RuntimeError("AppImage cache path cannot contain symlinks")
    info = cache.stat()
    if info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise RuntimeError("AppImage cache must be private and owned by current user")
    fd = os.open(cache/".lock", os.O_RDWR | os.O_CREAT | os.O_NOFOLLOW | os.O_CLOEXEC, 0o600)
    with os.fdopen(fd, "r+") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        original = digest(app)
        entry = cache/original
        tree = entry/"app"
        manifest = entry/"manifest.json"
        if entry.exists() or entry.is_symlink():
            if entry.is_symlink() or not entry.is_dir() or manifest.is_symlink() or not manifest.is_file():
                raise RuntimeError("AppImage cache integrity: invalid entry")
            try:
                recorded = json.loads(manifest.read_text())
            except (OSError, ValueError) as exc:
                raise RuntimeError("AppImage cache integrity: invalid manifest") from exc
            actual = tree_digest(tree)
            if recorded != {"source_sha256": original, "tree_sha256": actual}:
                raise RuntimeError("AppImage cache integrity mismatch")
            if digest(app) != original:
                raise RuntimeError("AppImage changed during validation")
            log.write_text("Verified cached extraction: " + str(tree) + "\n")
            return CachedAppImage(tree, original, actual, True)
        entries = [p for p in cache.iterdir()
                   if re.fullmatch(r"[0-9a-f]{64}", p.name) or p.name.startswith(".stage-")]
        if len(entries) >= MAX_ENTRIES:
            raise RuntimeError("AppImage cache capacity reached; retire unused entries explicitly")
        with tempfile.TemporaryDirectory(prefix=".stage-", dir=cache) as staging:
            pending = Path(staging)/"entry"
            pending.mkdir(mode=0o700)
            payload = pending/"app"
            extract_appimage(app, payload, log)
            if digest(app) != original:
                raise RuntimeError("AppImage changed during extraction")
            if not (payload/"AppRun").is_file() or not os.access(payload/"AppRun", os.X_OK):
                raise RuntimeError("AppImage extraction missing executable AppRun")
            if not (payload/"usr/bin/osu.Framework.dll").is_file():
                raise RuntimeError("AppImage extraction missing osu framework")
            actual = tree_digest(payload)
            (pending/"manifest.json").write_text(json.dumps({
                "source_sha256": original, "tree_sha256": actual})+"\n")
            pending.rename(entry)
        return CachedAppImage(tree, original, actual, False)
