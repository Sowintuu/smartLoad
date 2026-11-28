#!/usr/bin/env python3
"""Build SkunkCrafts Updater depots for smartLoad (docs/RELEASING.md).

    depot.py cfg --os linux --version 0.2.0 --base-url URL
    depot.py build --src DIR --out DIR --os linux --channel main
                   --version 0.2.0 --base-url URL
                   [--previous URL_OR_DIR] [--changelog CHANGELOG.md]

One depot per OS (the OS zips differ) and channel: <base-url>/<os>/main
and <base-url>/<os>/beta. ``cfg`` prints skunkcrafts_updater.cfg, shipped
in the OS zip and uploaded to both depots: ``module`` is always the main
depot, the beta is a public channel (``channel.Beta``), as the developer
guide (https://updater.skunkcrafts.com/PUBLISHING.md, 1.6 and 2.6)
requires. ``build`` copies the unpacked ``smartLoad`` folder of an OS zip
into a depot folder and writes the lists: whitelist (path|crc32),
sizeslist (path|bytes), blacklist (files of the previous depot that are
gone, so that no stale files stay in ui/_internal) and changelog.txt.
"""

import argparse
import os
import re
import shutil
import sys
import urllib.error
import urllib.request
import zlib
from pathlib import Path, PurePosixPath

NAME = "smartLoad"
OSES = ("linux", "windows", "macos")
CHANNELS = ("main", "beta")
BETA_CHANNEL = "Beta"

CFG = "skunkcrafts_updater.cfg"
WHITELIST = "skunkcrafts_updater_whitelist.txt"
SIZESLIST = "skunkcrafts_updater_sizeslist.txt"
BLACKLIST = "skunkcrafts_updater_blacklist.txt"
CHANGELOG = "changelog.txt"

# Files the plugin or the user write into the plugin folder; never in a
# depot, so an update leaves them alone (the updater never deletes files
# it does not list). Top level only, paths relative to smartLoad/.
USER_FILES = ("smartLoad.json",)
USER_DIRS = ("exports", "profiles/user", "skunkcrafts")
# Not published per OS: the macOS app bundle needs symlinks, which a
# depot cannot express (the macOS window is updated by zip).
OS_EXCLUDED_DIRS = {"macos": ("ui",)}


def depot_url(base_url, os_name, channel):
    return f"{base_url.rstrip('/')}/{os_name}/{channel}"


def make_cfg(version, os_name, base_url):
    """The configuration: shipped in the zip and uploaded to each depot."""
    return "".join(f"{key}|{value}\n" for key, value in (
        ("name", NAME),
        ("module", depot_url(base_url, os_name, "main")),
        ("version", version),
        ("locked", "false"),
        ("zone", "custom"),
        ("main_name", "Release"),
        (f"channel.{BETA_CHANNEL}", depot_url(base_url, os_name, "beta")),
    ))


def is_published(rel, os_name):
    """Whether the file at rel (PurePosixPath) belongs into the depot."""
    if any(part.startswith(".") for part in rel.parts):
        return False
    text = rel.as_posix()
    if len(rel.parts) == 1:
        if text in USER_FILES or text.startswith("skunkcrafts_updater"):
            return False
        if text.endswith(".log"):
            return False
    for folder in USER_DIRS + OS_EXCLUDED_DIRS.get(os_name, ()):
        if text == folder or text.startswith(folder + "/"):
            return False
    return True


def collect(src, os_name):
    """Sorted relative paths (str, '/' separated) of the published files."""
    paths = []
    for dirpath, dirnames, filenames in os.walk(src):
        dirnames.sort()
        for name in filenames:
            full = Path(dirpath) / name
            rel = PurePosixPath(full.relative_to(src).as_posix())
            if "|" in rel.as_posix():
                raise ValueError(f"'|' in a file name: {rel}")
            if is_published(rel, os_name) and full.is_file():
                paths.append(rel.as_posix())
    return sorted(paths)


def crc32_of(path):
    crc = 0
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            crc = zlib.crc32(block, crc)
    return crc & 0xFFFFFFFF


def parse_list(text):
    """Paths of a whitelist/sizeslist (path|value) or blacklist (path)."""
    paths = []
    for line in text.splitlines():
        line = line.strip()
        if line:
            paths.append(line.split("|", 1)[0])
    return paths


def read_previous(previous, name):
    """Text of a list of the previous depot ('' if there is none)."""
    if not previous:
        return ""
    if re.match(r"^https?://", previous):
        url = f"{previous.rstrip('/')}/{name}"
        try:
            with urllib.request.urlopen(url, timeout=30) as response:
                return response.read().decode("utf-8")
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return ""
            raise
    path = Path(previous) / name
    return path.read_text(encoding="utf-8") if path.is_file() else ""


def make_blacklist(new_paths, old_whitelist, old_blacklist):
    """Files to delete: in the previous depot (or its blacklist) but gone.

    Compared without case as well: on Windows and macOS a file renamed
    only in case is the same file, deleting it would delete the new one.
    """
    keep = {p.casefold() for p in new_paths}
    gone = set(parse_list(old_whitelist)) | set(parse_list(old_blacklist))
    return sorted(p for p in gone if p.casefold() not in keep)


def _clean(text):
    text = re.sub(r"\*\*(.+?)\*\*", r"\1", text)
    return text.replace("`", "")


def make_changelog(markdown, version, channel):
    """changelog.txt for the client from CHANGELOG.md.

    Format of the developer guide (1.5): newest version first as a bare
    line, entries starting with "- ", a blank line between versions. It
    starts at `version`; the main channel leaves out the betas.
    """
    sections = re.findall(r"^## \[([^\]]+)\][^\n]*\n(.*?)(?=^## \[|\Z)",
                          markdown, re.MULTILINE | re.DOTALL)
    out = []
    started = False
    for name, body in sections:
        started = started or name == version
        if not started or not re.match(r"^\d+\.\d+\.\d+(b\d+)?$", name):
            continue
        if channel == "main" and "b" in name and name != version:
            continue
        entries = []
        group = ""
        for line in body.splitlines():
            if line.startswith("### "):
                group = line[4:].strip()
            elif re.match(r"^\s*- ", line):
                text = _clean(line.split("- ", 1)[1].strip())
                entries.append(f"{group}: {text}" if group else text)
            elif line.strip() and entries:
                entries[-1] += " " + _clean(line.strip())
        out.append("\n".join([name] + [f"- {e}" for e in entries]))
    if not started:
        raise ValueError(f"no section '## [{version}]' in the changelog")
    return "\n\n".join(out) + "\n"


def build(src, out, os_name, channel, version, base_url, previous=None,
          changelog_md=None):
    """Writes the depot into out (emptied first). Returns the summary."""
    src = Path(src)
    out = Path(out)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    paths = collect(src, os_name)
    whitelist = []
    sizes = []
    for rel in paths:
        source = src / rel
        target = out / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
        whitelist.append(f"{rel}|{crc32_of(source)}")
        sizes.append(f"{rel}|{source.stat().st_size}")
    blacklist = make_blacklist(paths, read_previous(previous, WHITELIST),
                               read_previous(previous, BLACKLIST))
    write = {
        WHITELIST: whitelist,
        SIZESLIST: sizes,
        BLACKLIST: blacklist,
    }
    for name, lines in write.items():
        (out / name).write_text("".join(f"{line}\n" for line in lines),
                                encoding="utf-8", newline="\n")
    if changelog_md is not None:
        (out / CHANGELOG).write_text(
            make_changelog(changelog_md, version, channel),
            encoding="utf-8", newline="\n")
    (out / CFG).write_text(make_cfg(version, os_name, base_url),
                           encoding="utf-8", newline="\n")
    total = sum(int(line.rsplit("|", 1)[1]) for line in sizes)
    return {"files": len(paths), "bytes": total, "deleted": blacklist}


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    for name in ("cfg", "build"):
        p = sub.add_parser(name)
        p.add_argument("--os", required=True, choices=OSES)
        p.add_argument("--version", required=True)
        p.add_argument("--base-url", required=True)
        if name == "build":
            p.add_argument("--src", required=True)
            p.add_argument("--out", required=True)
            p.add_argument("--channel", required=True, choices=CHANNELS)
            p.add_argument("--previous", default=None,
                           help="URL or folder of the depot published so "
                                "far (for the blacklist)")
            p.add_argument("--changelog", default=None,
                           help="CHANGELOG.md for changelog.txt")
    args = parser.parse_args(argv)
    if args.command == "cfg":
        sys.stdout.write(make_cfg(args.version, args.os, args.base_url))
        return 0
    changelog_md = None
    if args.changelog:
        changelog_md = Path(args.changelog).read_text(encoding="utf-8")
    summary = build(args.src, args.out, args.os, args.channel, args.version,
                    args.base_url, args.previous, changelog_md)
    print(f"{args.os}/{args.channel} {args.version}: {summary['files']} "
          f"files, {summary['bytes'] / 1e6:.1f} MB, "
          f"{len(summary['deleted'])} in the blacklist")
    for path in summary["deleted"]:
        print(f"  delete: {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
