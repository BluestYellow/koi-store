# Reviewing Koi Store history

The first public source snapshot, `e3cebf4`, imported the existing application at 0.17.1. The source, tests and packaging arrived together. The repository does not establish a commit order for features inside that snapshot. Use `git show e3cebf4:src/transactions.cpp` to inspect the original implementation.

| Revision | Review boundary |
| --- | --- |
| `67f6250` | Flatpak session bus isolation in headless tests |
| `00b40f4` | Licensing and packaging for 0.17.2 |
| `707711a` | Homebrew and Flathub setup |
| `3803a03` | Published 0.18.0 merge and starting point for the stabilization series |

## Review a branch

Use a full clone. For the series after 0.18.0, run the following commands.

```sh
git log --reverse --oneline 3803a03..HEAD
python3 tests/history.py HEAD
git diff --check 3803a03 HEAD
```

For a new topic, run `python3 tests/history.py --base "$(git merge-base origin/main HEAD)"`.
The checker reviews non-merge titles, version changes and whitespace.
Review the combined diff and run the [regression checks](verification.md) separately.
Keep published IDs and tags intact. Revert shared mistakes with a new commit.
