"""Review private commits before integration. Run from the repository root."""
import argparse
import re
import subprocess


def git(*args):
    return subprocess.check_output(["git", *args], text=True).strip()


def resolve(ref):
    return git("rev-parse", "--verify", "--end-of-options", ref + "^{commit}")


def version(commit):
    project = git("show", f"{commit}:CMakeLists.txt")
    return re.search(r"project\(KoiStore VERSION ([0-9.]+) ", project)[1]


def verify(base, tip):
    if git("merge-base", base, tip) != base:
        raise SystemExit("Choose a base that is an ancestor of the tip.")
    commits = git("rev-list", "--reverse", "--no-merges", f"{base}..{tip}").splitlines()
    for commit in commits:
        title = git("show", "-s", "--format=%s", commit)
        if not re.fullmatch(r"[a-z]+(?:\([^)]+\))?!?: .+", title):
            raise SystemExit(f"Use a Conventional Commit title: {title}")
        if re.search(r"\bstep \d+\)?$", title, re.I):
            raise SystemExit(f"Remove the development counter: {title}")
        if len(title) > 72:
            print(f"Consider shortening: {title}")
        if version(commit) != version(commit + "^") and not title.startswith("chore(release): "):
            raise SystemExit(f"Reserve version changes for release preparation: {title}")
        git("diff", "--check", commit + "^", commit)
    print(f"Checked {len(commits)} non-merge commits.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tip", nargs="?", default="HEAD")
    parser.add_argument("--base", default="3803a031355fe2b9827368dc6a5cb10f208e763b")
    args = parser.parse_args()
    verify(resolve(args.base), resolve(args.tip))
