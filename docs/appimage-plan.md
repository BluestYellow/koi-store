# Local AppImage support for Koi Store

Proposed design against `main` at `f9ab6d9`. No feature, packaging change or release number is implied. The [FUSE study](appimage-fuse.md) explains the launch policy and the [isolated lab](appimage-lab.md) reproduces the two main failure classes.

## User experience

1. Open one local file with **Open Package**, drag and drop or **Open With**. Koi should advertise `application/vnd.appimage`. Keep the user's current default handler. Double-click behavior depends on the file manager and the user's choice.
2. Review the name, icon, version if known, architecture, size, original path, managed destination and launch readiness. Identify publisher information as supplied by the file. Make clear that a normal AppImage can access the user's files, even when running without FUSE. Offer **Run Once**, **Install** and **Cancel**. Opening a review never means consent to execute.
3. Explain specific launch problems inline. Offer **Run without FUSE** where applicable and explain its extra startup time and storage cost. A working local review must not depend on network access, PackageKit authorization or a working mount. Never start an application just to test it.
4. After integration, show one **Installed** entry with an AppImage source label, **Open**, launch preferences, **Replace from File** and **Remove**. Use the same launch policy from the Cutefish menu and Koi. Failed launches leave the installation available for repair or removal.
5. For a duplicate, distinguish the same bytes, an explicit replacement of a selected installation and an independent copy. Names, icons, desktop IDs and version strings cannot establish that two files share a publisher. Never silently replace an installation.

Start with conventional local **Type 2, ELF64 little-endian x86-64, SquashFS 4** images on Debian 13 amd64. Explain Type 1 ISO, DwarFS, unsupported compression, 32-bit and foreign architecture cases. Never advertise generic ELF handling. Defer a remote catalog, automatic updates, CLI integration, custom launch commands, arbitrary managed roots and migration from other managers.

## Design choices

### Inspect data without executing it

Use a worker with a read-only source and a private staged file. Reject remote URLs, nonregular files, links, unexpectedly changing inputs and excessive sizes. Open the source with no-follow and nonblocking semantics, verify the descriptor, stream into a private nonexecutable copy and compute SHA-256. Recheck the selected input and reviewed copy before approval takes effect. A digest binds the review to bytes. It does not authenticate a publisher.

Validate ELF magic, `AI` and type at bytes 8–10, class, endianness, machine and section layout with checked offsets and lengths. For the layout used by the [reference runtime](https://github.com/AppImage/type2-runtime/blob/fedfad51acc2860b2916a1eef32ba4a500ff31ef/src/runtime/runtime.c), compare the section table end with the last section's file end. Reject ambiguous layouts, unsupported extended numbering, overflow and out-of-bounds reads. Verify the SquashFS superblock at the computed boundary, including version, block size and bytes used. Do not scan for an arbitrary `hsqs` match. Never call the input with `--appimage-offset`, `--appimage-version`, `--appimage-extract`, `--appimage-mount` or any other argument during inspection.

| Reader option | Decision |
| --- | --- |
| [Debian unsquashfs](https://manpages.debian.org/trixie/squashfs-tools/unsquashfs.1.en.html) | First prototype. One CPU, explicit offset, bounded root listing and exact `-no-wildcards -cat` reads. Tested with fixtures. Text listings cannot safely represent all possible filenames. Accept only unambiguous names and fail closed on malformed entries. |
| [libsquashfs](https://packages.debian.org/trixie/libsquashfs-dev) | Evaluate in an isolated helper if reliable inode types, internal symlink resolution or binary-safe enumeration require it. Higher implementation cost. Verify required codecs and embedded offsets before selecting it. |
| libappimage or a general archive extractor | Evaluate only if the first two readers miss required formats. Audit dependencies and automatic integration behavior. Avoid a second installation registry or whole-tree extraction for preview. |
| Runtime flags and FUSE mounts | Excluded from metadata inspection. They execute publisher code even if they only print a number. |

Run the reader in a separate restricted process. Prototype [bubblewrap](https://manpages.debian.org/trixie/bubblewrap/bwrap.1.en.html) with no network, user home, session bus, host devices or writable host mounts. Supply only runtime dependencies and a fixed read-only input path. Use absolute tool paths and argument arrays. Bound time, memory, output on both streams, entry count and decoded image size. Terminate the entire reader group on cancellation. Test initial limits of one CPU, 5 seconds, 256 MiB, 64 KiB each for listing and desktop data, 2 MiB for icon bytes and 4 megapixels for decoding. Tune against realistic fixtures before release.

Follow the [AppDir layout](https://docs.appimage.org/reference/appdir.html). Verify `AppRun` and a single root desktop file. Handle root links only if the full chain resolves inside the image with bounded depth and no cycles. Reject control characters, unsafe path components and option-like entry names. Treat names and descriptions as plain text. Use a safely decoded and re-encoded PNG or a generic icon. Never load arbitrary host paths, remote icons or active content. Missing optional metadata should degrade gracefully. Missing isolation, uncertain structure or unavailable tools must produce an actionable limited review with execution and integration disabled. No unsafe fallback.

### Keep ownership unambiguous

Use a generated installation UUID and user scope for identity. Store a schema-versioned record under `$XDG_DATA_HOME/koi-store/appimages/<uuid>/` with [XDG defaults](https://specifications.freedesktop.org/basedir/latest/). Keep immutable revisions under that root, keyed by digest with fixed executable names. Record the active digest, architecture, size, reviewed display fields, launch preference, generated asset fingerprints and optional previous revision. Derive paths from validated IDs. Never accept arbitrary deletion paths from a manifest.

- Copy by default. Leave downloads, source permissions, existing Gear Lever directories, launchers, icons and settings alone. Detect neighboring [portable directories](https://docs.appimage.org/user-guide/portable-mode.html) such as `.home` and `.config`. Warn that a relocated copy can start with a different profile. Defer importing portable profiles. Do not silently use a staged copy as if it retained portable state.
- **Run Once** uses a reviewed private executable copy with no persistent launcher. Explain the copy and profile implications first. Block an unreviewed workaround for `noexec` and preserve any newly created user data. Treat a lingering child or unknown files as a reason to postpone cleanup.
- For install, lock the target, check space and destination policy, stage on the destination filesystem, verify bytes, set user-only execution on the copy and publish the revision. Use an atomic manifest switch. Flush staged writes and parent directories before retiring the old generation. Generate a unique desktop ID and owned PNG icon. Track pending changes for crash recovery across directories. An individual atomic rename cannot commit the whole installation.
- Generate a minimal [desktop entry](https://specifications.freedesktop.org/desktop-entry/latest/exec-variables.html) with a fixed installed Koi launcher helper and a validated UUID. Never import `Exec`, `TryExec`, actions, environment, DBus activation, MIME registrations or field codes from the bundle. Validate with `desktop-file-validate`. Decide how to communicate that removal of Koi disables managed shortcuts while the files remain.
- Have that helper resolve the reviewed record, recheck ownership and digest off the UI thread, reject changed bytes and supervise only the selected payload as the user. Prevent substitution between verification and execution. Test descriptor-based execution against runtimes that resolve `/proc/self/exe` and reopen paths. If necessary, launch from a private verified snapshot. Preserve the graphical session. Bound and continuously drain startup output without blocking the payload when Koi closes. Send structured failure codes to Koi or show a standalone recovery dialog.
- For replacement, show both versions and digests. Serialize changes by UUID and reject stale plans. Keep the working revision until publication succeeds. Mark a manually modified or self-updated file as changed and require a new review. Never overwrite a running file. Defer retirement while a launch lease is active. Rollback restores the previous binary and matching launcher metadata only. It cannot undo application data migrations.
- For removal, show the exact managed files. Revalidate owner, directory chain, identity and fingerprints. Preserve changed launchers, unexpected files, portable data and personal settings. Unpublish the owned launcher before retiring the revision. Provide recovery for partial removal. Never recursively delete a user-selected folder. Keep shared caches outside the cleanup scope.

### Changes to existing Koi code

| Area | Integration requirement |
| --- | --- |
| `packaging/org.koi.Store.desktop`, `main.cpp`, `window.cpp`, `monitor.cpp`, `operations.cpp` | Unify chooser, drag, CLI and single-instance routing. Validate local URLs before path conversion. Preserve `-- %u` and queued reviews. Today `Window::installFile` sends every non-DEB input to `inspectFlatpak`. Split dispatch before that fallback. |
| `store.h`, `preview.cpp`, `details.cpp`, `installdialog.cpp` | Append `Source::AppImage` without renumbering existing values. `Source::File` specifically means local Debian. Use a typed preview and approval object with staging lifetime, digest, target and launch diagnostics. Keep selection and generation checks. |
| `catalog.cpp`, `debian.cpp`, `search.cpp`, `discovercache.cpp` | Merge lightweight registry records with the desktop inventory before indexing. Suppress only an exact verified managed launcher duplicate. Preserve external launchers as unmanaged. Avoid scanning the home directory or hashing every image on startup. Keep local rows out of Discover and its numeric source cache. |
| `jobs.cpp`, `activity.cpp`, `transactions.cpp`, `removal.cpp`, `storage.cpp` | Route jobs to user-only operations. Keep `key()` and `updateId()` stable through replacement. Avoid the Debian and Flatpak paths, generic folder guesses and private-data cleanup. Use the existing queue, cancellation and closed diagnostic categories. |
| `operations.cpp` and a small launcher executable | Current `watchLaunch` discards output and `gio launch` can return before an app fails. Route managed launches directly through the helper. Keep existing sources unchanged. Ensure the menu also works with the store closed. |
| `updates.cpp`, `updatepolicy.cpp` and `monitor.cpp` | Exclude manual-only images from Update All, background checks and freshness claims. Preserve other providers' pending updates after local writes. |
| `CMakeLists.txt`, `tests/package.sh` and CI | Package the helper and declare the selected reader and isolation tools explicitly. External commands are invisible to automatic shared library dependency detection. No unconditional FUSE 2 dependency. Exercise native and Qt fallback packages. |

## Delivery and test gates

Keep each increment reversible. Write the smallest failing regression first, confirm the failure, implement it and rerun affected tests before refactoring. Keep unfinished entry points private until the lifecycle works end to end. The highest uncertainty lies in reader isolation, desktop launch supervision and cleanup after crashes. Prototype these before committing to a release schedule.

| Order | Deliverable | First acceptance tests |
| --- | --- | --- |
| 1 | Passive reader and classification | A sentinel ELF with an executable marker never runs. Exercise gzip and Zstandard, wrong CPU, Type 1, a fake extension, truncated and overflowing tables, duplicate entries, hostile links, bad icons, excessive output and timeout. No tool can read a private host canary. |
| 2 | Launch policy and supervisor | Reproduce the [lab matrix](appimage-lab.md) with simulated probes and controlled child processes. Cover missing library with FUSE 3 installed, denied device, missing helper, policy restriction, unknown runtime, forged output, extraction failure, early payload failure and a child outliving Koi. Exactly one start per approval. |
| 3 | Registry, installation and removal | Use disposable XDG roots. Change the file after review, swap a parent directory, inject low space and interrupt each publish step. Restart, recover and remove. Assert no damage to original files, modified shortcuts, other managers, sibling installs or profiles. |
| 4 | Native review, menu and inventory | Open via chooser, drop, CLI, URL and private D-Bus activation. Test spaces, percent signs, Unicode and leading hyphens. Cancel and verify no changes. Launch with Koi open and closed. Verify one Installed row, no duplicate in search, correct icon on first load and no cross-provider collision. |
| 5 | Replacement, rollback and optional repair | Simulate same-name independent apps, same digest, queued conflicts, a live revision, interrupted replacement and reset of compatibility choices. Simulate unavailable APT candidates, a changed plan, removal of FUSE 3, canceled authorization and successful recheck. No package operation during import. |
| 6 | Packaging and desktop validation | Check both builds, translations, both color schemes, narrow layouts and 150 percent scale. Verify a fresh package, upgrade and removal in disposable sessions, with and without FUSE. Test offline and with another handler selected. |

Use `tests/tests.cpp` for engine decisions, `tests/desktop.cpp` for observable UI, `tests/activation.sh` for routing and `tests/cutefish.sh` for a disposable environment without a host FUSE device. Provide generated fixtures instead of bundling third-party executables. Keep the real-runtime lab opt-in and offline. The existing headless test cannot prove successful mounting. Add a separate disposable VM with FUSE enabled and a regular Cutefish login. Check direct startup, a second launch, clean unmount, menu recovery and user cancellation there.

Follow [the verification guide](verification.md). Measure startup with empty and populated registries, peak reader memory, free space before and after extraction, cancellation latency and normal versus compatibility launch time. Require responsive first paint, no synchronous catalog I/O, no new background network traffic and no orphaned managed mounts. Update the user guide, architecture and Unreleased notes when behavior ships.

## Later work on updates

Manual replacement is sufficient for the local feature. The [upstream update model](https://docs.appimage.org/packaging-guide/optional/updates.html) allows publishers to embed a descriptor such as `zsync` or `gh-releases-zsync` in `.upd_info`. It can be empty, stale or controlled by an untrusted author. Never run the image to read it. Avoid inferring an update source from the filename.

1. Add opt-in checks per installation. Show the publisher endpoint before contact. Parse supported descriptors strictly. Restrict schemes, destinations, redirects, sizes and timeouts. Keep network access out of import, launch and offline inventory.
2. Resolve exactly one matching release and architecture. Prefer a complete staged download first. Treat delta transfer as an optimization. Never patch the live file. Check a trusted publisher signature or independently authenticated digest where available. A hash supplied by the same untrusted site cannot independently establish origin.
3. Review origin, digest, version, architecture and launch-mode changes. Recheck the approved target, use the same replacement transaction and keep rollback available. Block unattended installation and Update All until authenticity, freshness, revocation and provider failure behavior have separate acceptance tests.

A later design can address custom folders, explicit migration, CLI tools and other formats. Each needs an ownership model and independent tests before it can change or delete external files.
