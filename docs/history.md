# Reviewing Koi Store history

The first public source snapshot, `e3cebf4`, imported the existing application at 0.17.1. The source, tests and packaging arrived together. The repository does not establish a commit order for features inside that snapshot. Use `git show e3cebf4:src/transactions.cpp` to inspect the original implementation.

| Revision | Review boundary |
| --- | --- |
| `67f6250` | Flatpak session bus isolation in headless tests |
| `00b40f4` | Licensing and packaging for 0.17.2 |
| `707711a` | Homebrew and Flathub setup |
| `3803a03` | Published 0.18.0 merge and starting point for the stabilization series |
| `89275ab` | Published 0.26.2 merge with the consolidated stabilization history |
| `f9ab6d9` | Qt 6.10 build fix from [PR #4](https://github.com/BluestYellow/koi-store/pull/4) |

## Review a branch

Use a full clone. For the series after 0.18.0, run the following commands.

```sh
git log --reverse --oneline 3803a03..HEAD
python3 tests/history.py HEAD
git diff --check 3803a03 HEAD
```

For a new topic, run `python3 tests/history.py --base "$(git merge-base origin/main HEAD)"`.
The checker reads committed files at the selected tip. It checks Conventional Commit titles, including merges, and reports titles longer than 72 characters. A merge may inherit a version from either parent. A new version belongs in a `chore(release)` commit.

- Keep the latest linked changelog entry and AppStream release in sync with CMake, including the date and release URL. Update the README download link and version badge. Keep the Debian changelog header tied to the CMake version and package revision.
- When referring to a commit, use a reachable ID after `commit`, `from`, `reverts` or `see`. A local branch outside the reviewed history will be unavailable to readers.
- The checker compares zero-context Git patch IDs against the first parent, including the combined changes introduced by a merge. It flags equivalent patches on divergent branches. Review partial overlaps and intentional backports separately.

The hosted history job checks push and manual workflow revisions and uses the contributor's head commit for pull requests. Run `python3 tests/test_history.py` to exercise the checker with temporary repositories.

Review the combined diff and run the [regression checks](verification.md) separately.
Keep published IDs and tags intact. Revert shared mistakes with a new commit.
