# Developing Koi Store

## Before you start

Use [Koi Store issues](https://github.com/BluestYellow/koi-store/issues) for bugs and feature proposals. For a visible fix, include the steps to reproduce it and before-and-after screenshots from a Cutefish session. Check both color schemes and the narrowest window. Follow the [Cutefish design rules](https://cutefish.org/docs/design-rules/) and remove personal details from attachments.

Koi Store is maintained independently. For a change to Cutefish itself, consult its [contribution guide](https://cutefish.org/docs/contributing/). Propose new features there in an issue before writing code.

## Branches and history

The Linux workflow checks commit history, release metadata and the Qt fallback on pushes and pull requests. Its native job runs on pushes to main and manual dispatches from main using a dedicated, disposable Linux runner labeled cutefish. Keep pull requests off this runner. Provide Python 3, lintian, squashfs-tools, bubblewrap with user namespaces, cutefish-compositor with headless output support, the native dependencies listed in README.md and all thirteen CTest suites. Use -DKOI_REQUIRE_NATIVE=ON for an equivalent local check. Configuration fails if Wayland support or native controls are missing.

See the [history guide](docs/history.md) for the initial import, review boundaries and branch checks.

Keep `main` buildable. Start short branches from an updated main, such as `feat/flatpak-scopes`, `fix/cache-symlinks`, or `docs/release`. Use `git switch -c feat/name` or `git worktree add -b fix/name ../store-fix main` for isolated work. Keep commits focused and independently reviewable. Use Conventional Commits, for example `fix(flatpak): preserve the installed branch`. Mark incompatible changes with `!` and describe the migration.

Keep a behavior and its regression test together. Fold private follow-up fixes into the same change when they correct work still under review. Keep independently reversible changes separate. Aim for titles of 72 characters or fewer. Explain motivation and tradeoffs in the body when useful. Omit step numbers and routine version suffixes.

Run `python3 tests/history.py --base "$(git merge-base origin/main HEAD)"` in a full clone before integration. Review `git diff --check` and `git diff --staged`. Run the tests in README.md. Before release, run the [native and fallback checks](docs/verification.md) and confirm that all thirteen suites are present. Include screenshots for UI changes and document package manager behavior, authorization, offline behavior, and rollback for transactions. Open a pull request using the template. Rebase only private work. Revert shared changes with `git revert`.

Use `git log --oneline --graph --decorate --all` to inspect history and `git bisect` with a reproducible failing test for regressions. Use `git stash push -u -m "work in progress"` for a temporary local snapshot. Inspect it before applying.

## Reviewing pull requests

Review the full diff against the current base. Record the commit reviewed, findings, test results, remaining gaps and rollback plan. Recheck any changes to the head or base before merging. All applicable CI checks must pass, discussions and blocking findings must be resolved, and repository rules and branch protections must be satisfied.

- **Solo maintenance.** For the sole maintainer's own PRs, a documented technical review with Codex and the maintainer's explicit authorization to merge that PR are sufficient when GitHub permits it. This review does not count as an independent GitHub approval.
- **External contributions.** An authorized reviewer other than the author must approve the PR on GitHub.

Use a merge commit to preserve the reviewed history. Verify the resulting commit on `main` and check both the Qt and native jobs before releasing.

## Releases

Keep the project version stable between releases. Group user-visible changes under Unreleased in CHANGELOG.md. Update guides and verification instructions when behavior or procedures change. Avoid a per-commit log in documentation.

Prepare the version once in a `chore(release)` commit. Synchronize build examples, release notes and Debian metadata, then compare the built executable and package versions. Follow Semantic Versioning. During 0.x, use minor versions for features and patch versions for fixes. Keep the project version in CMakeLists.txt. Update CHANGELOG.md, test a clean build and package, and verify upgrades and removal in a disposable Cutefish session. Record any untested integrations. Create an annotated tag on the tested commit, for example `git tag -a v0.1.0 -m "Koi Store 0.1.0"`. Use signed tags when a signing key is available. Never move a published tag. Create a new patch release to fix it.

Publish only with authorization. Keep generated packages out of Git. Include a SHA-256 checksum with each release package. For a supported maintenance line branch from its tag as `release/0.1` and cherry-pick reviewed fixes with `git cherry-pick -x`.
