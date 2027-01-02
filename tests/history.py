"""Review a committed branch and its release metadata in a full clone."""
import argparse
import re
import subprocess
import xml.etree.ElementTree as ET
from functools import lru_cache


def git(*args):
    return subprocess.check_output(["git", *args], text=True).strip()


def resolve(ref):
    return git("rev-parse", "--verify", "--end-of-options", ref + "^{commit}")


@lru_cache(None)
def version(commit):
    project = git("show", f"{commit}:CMakeLists.txt")
    match = re.search(r"project\(KoiStore VERSION (\d+\.\d+\.\d+) ", project)
    if not match:
        raise SystemExit(f"{commit[:10]}: missing Koi Store version in CMakeLists.txt")
    return match[1]


def verify_release(tip):
    number = version(tip)
    url = f"https://github.com/BluestYellow/koi-store/releases/tag/v{number}"
    metadata = "packaging/org.koi.Store.metainfo.xml"
    release = ET.fromstring(git("show", f"{tip}:{metadata}")).find("releases/release")
    if (release is None or release.get("version") != number
            or release.findtext("url") != url or not release.get("date")):
        raise SystemExit(f"{metadata}: expected {number} as the latest release")
    notes = git("show", f"{tip}:CHANGELOG.md")
    latest = next((line for line in notes.splitlines() if line.startswith("## [")), None)
    if latest != f"## [{number}]({url}) - {release.get('date')}":
        raise SystemExit(f"CHANGELOG.md: expected {number} with the AppStream date and URL")
    readme = git("show", f"{tip}:README.md")
    if f"[Download {number}]({url})" not in readme:
        raise SystemExit(f"README.md: expected a download link for {number}")
    for line in readme.splitlines():
        if line.startswith("[![Version ") and not (
            line.startswith(f"[![Version {number}](") and f"/badge/version-{number}-" in line
            and line.endswith(f"]({url})")
        ):
            raise SystemExit(f"README.md: stale version badge for {number}")
    debian = "packaging/changelog.Debian.in"
    if not git("show", f"{tip}:{debian}").startswith(
        "koi-store (@PROJECT_VERSION@-@CPACK_DEBIAN_PACKAGE_RELEASE@) "
    ):
        raise SystemExit(f"{debian}: use the project version and Debian revision")


def patch_id(parent, commit):
    # A merge's first-parent delta can match a combined patch on another branch.
    patch = subprocess.check_output(["git", "diff", "--no-ext-diff", "--no-textconv",
                                     "--no-renames", "-U0", parent, commit])
    result = subprocess.check_output(["git", "patch-id", "--stable"], input=patch)
    return result.split()[0] if result else None


def verify(base, tip):
    if git("merge-base", base, tip) != base:
        raise SystemExit("Choose a base that is an ancestor of the tip.")
    commits = git("rev-list", "--topo-order", "--reverse", f"{base}..{tip}").splitlines()
    reachable = git("rev-list", tip).splitlines()
    patches = {}
    for commit in commits:
        parents = git("show", "-s", "--format=%P", commit).split()
        message = git("show", "-s", "--format=%B", commit)
        title = message.splitlines()[0] if message else ""
        if not re.fullmatch(r"[a-z]+(?:\([^)]+\))?!?: .+", title):
            raise SystemExit(f"{commit[:10]}: use a Conventional Commit title: {title}")
        if re.search(r"\bstep \d+\)?$", title, re.I):
            raise SystemExit(f"Remove the development counter: {title}")
        if len(title) > 72:
            print(f"Consider shortening: {title}")
        for ref in re.findall(r"\b(?:commit|from|reverts|see) `?([0-9a-f]{7,40})\b", message, re.I):
            if not any(oid.startswith(ref.lower()) for oid in reachable):
                raise SystemExit(f"{commit[:10]}: Unreachable commit reference {ref}")
        if version(commit) not in {version(p) for p in parents} and not title.startswith("chore(release): "):
            raise SystemExit(f"Reserve version changes for release preparation: {title}")
        git("diff", "--check", parents[0], commit)
        key = patch_id(parents[0], commit)
        if key:
            for previous in patches.setdefault(key, []):
                if git("merge-base", previous, commit) != previous:
                    raise SystemExit(f"Duplicate patch on parallel branches: {previous[:10]} and {commit[:10]}")
            patches[key].append(commit)
    verify_release(tip)
    print(f"Checked {len(commits)} commits including merges and release {version(tip)}.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tip", nargs="?", default="HEAD")
    parser.add_argument("--base", default="3803a031355fe2b9827368dc6a5cb10f208e763b")
    args = parser.parse_args()
    verify(resolve(args.base), resolve(args.tip))
