# AppImage and FUSE on Cutefish

Engineering study for Debian 13 (trixie), amd64. This is a proposal. See the [implementation plan](appimage-plan.md) for the delivery sequence and the [lab](appimage-lab.md) for the experiments.

**Recommendation.** Make local review, integration, replacement and removal independent of FUSE. Prefer a normal launch. When mounting looks unavailable, offer **Run without FUSE** for compatible runtimes before asking the user to change the system. Keep an optional repair for the legacy library separate from installing an app. Never execute the file to decide whether it can run.

## Why the same desktop can run one image and reject another

An [AppImage](https://docs.appimage.org/reference/architecture.html) contains an executable runtime and a payload. For conventional Type 2 images the runtime mounts an embedded SquashFS filesystem read-only, starts `AppRun` and manages the mount lifetime. The publisher chose the runtime when building the file. Installing a newer system library does not replace the embedded code.

| Layer | What the launcher needs | What to check |
| --- | --- | --- |
| File and CPU | A supported ELF, interpreter when dynamic, executable file and executable filesystem | Check class, byte order, machine, interpreter, permissions and mount flags. A missing ELF interpreter can look like a missing file. |
| Legacy userspace ABI | Some runtimes load `libfuse.so.2` at launch | Check the matching architecture in the actual launch environment. `dlopen` dependencies can be absent from `DT_NEEDED`. |
| Static runtime | The [upstream static build](https://github.com/AppImage/type2-runtime) includes the FUSE library | Normal launch can still require the kernel device and a permitted mount helper. |
| Kernel and session | The [FUSE device](https://www.kernel.org/doc/html/latest/filesystems/fuse/fuse.html) and permission to mount | Check a character device and an open/close with `O_RDWR` and `O_CLOEXEC`. A successful open proves only device access. |
| Mount helper | A working `fusermount` or `fusermount3` as expected by the runtime | Check trusted helper paths, execution, mount policy, `nosuid` and [NoNewPrivs](https://docs.kernel.org/userspace-api/no_new_privs.html). A container, security policy or namespace can change the result. |
| Scratch space | A usable temporary directory for the mount point or extracted tree | Check ownership, write access, available bytes and inodes. Extracted executables need an executable filesystem. |
| Payload | Working dependencies and an application-specific security model | A missing GLIBC version, display error, GPU failure or [Electron sandbox failure](https://docs.appimage.org/user-guide/troubleshooting/electron-sandboxing.html) requires a different diagnosis. |

The [legacy source](https://github.com/AppImage/AppImageKit/blob/2b8f5b39c41d3895e6b6b88a45b1905f4ffce4ef/src/runtime.c) handles extraction before loading the library. The [static source](https://github.com/AppImage/type2-runtime/blob/fedfad51acc2860b2916a1eef32ba4a500ff31ef/src/runtime/runtime.c) includes a search for a suitable helper and an override through `FUSERMOUNT_PROG`. Runtime behavior varies. ELF strings, interpreter presence, extensions, MIME types and publisher version numbers are hints. No individual marker establishes compatibility or trust.

### Debian package mapping

| Debian 13 amd64 package | Effect |
| --- | --- |
| [libfuse2t64](https://packages.debian.org/trixie/amd64/libfuse2t64/filelist) | Supplies `libfuse.so.2`. This is the concrete candidate for older x86-64 images. The package suffix changed while the library name stayed the same. |
| [libfuse3-4](https://packages.debian.org/trixie/amd64/libfuse3-4/filelist) | Supplies `libfuse3.so.4`, a different ABI. The file version and SONAME can differ. |
| [fuse3](https://packages.debian.org/trixie/amd64/fuse3/filelist) | Supplies both helper names. A machine can have both helpers and still lack the legacy library. |
| [fuse](https://packages.debian.org/trixie/fuse) | Transitional package on trixie. It does not supply the missing ABI. Other releases have different relationships. |

On the test system, `libfuse2t64` 2.9.9-9 and `fuse3` 3.17.2-3 coexisted. The local package index listed `libfuse2` as provided by `libfuse2t64` with no separate candidate. `fusermount` resolved to `fusermount3`. A native amd64 process loaded both SONAMEs and opened and closed `/dev/fuse`. No mount was attempted on the host. These checks cannot reconstruct the loader state of an earlier process.

For other distributions and architectures, report the missing capability. Never guess a package from the desktop name, install a foreign architecture, replace FUSE 3, link different SONAMEs together, change device permissions, modify group membership, grant capabilities or disable sandboxing. Follow the [upstream troubleshooting guide](https://docs.appimage.org/user-guide/troubleshooting/fuse.html) with the target release's own package metadata.

## Evidence and limits

Two preexisting amd64 Type 2 samples were inspected as read-only data. Both had SquashFS 4.0, `AppRun`, one root desktop entry, a PNG and `.DirIcon`. One had a dynamic loader reference and `libfuse.so.2`, gzip compression and empty update information. The other had no such references, Zstandard compression and populated update information. Both contained the extract-and-run option string. A bounded root listing worked for both in a private environment without a FUSE device. No application code from these files ran. The samples establish format diversity only.

In a separate [controlled test](appimage-lab.md), a legacy image failed to load `libfuse.so.2` even with the FUSE 3 library available. Adding only the legacy library changed the error to a missing device. A static runtime reached the mount path in both environments. Both ran the test payload through extraction in both environments. An unusable temporary path produced the same exit code as some mount failures. **An exit code alone cannot diagnose FUSE.**

[Gear Lever's provider](https://github.com/mijorus/gearlever/blob/3f10bd65905b6aa1fbff10c28051e88e143c2b8a/src/providers/AppImageProvider.py) shows how to collect metadata with external tools, integrate a launcher and recognize a generic FUSE message. Its optional fallback can execute the input for extraction. Koi should stop at a limited preview or an explicit unsupported result if passive inspection fails. Its [host command adapter](https://github.com/mijorus/gearlever/blob/3f10bd65905b6aa1fbff10c28051e88e143c2b8a/src/lib/terminal.py) can relay child output. The name of the process recording an error does not establish which loader or namespace failed.

## Launch decisions

Run preflight as the desktop user in the **launcher** environment. The metadata reader intentionally has fewer privileges. A probe inside that reader would falsely report missing FUSE on many healthy systems. Do not load libraries from the image, current directory or an untrusted search path. Use a clean, isolated native probe for the system ABI if needed. Keep its result advisory.

| Evidence | User-facing result and next action |
| --- | --- |
| Unsupported CPU, ELF class, Type 1 ISO, unknown filesystem, truncated file | Identify the incompatible format or architecture. Offer a matching build. Stop before any dependency prompt. |
| Execution denied, missing interpreter or `noexec` source | Explain the specific problem. Do not silently move code around a policy restriction. A deliberate install may create an executable managed copy on an allowed filesystem. |
| Legacy marker and verified missing ABI | Warn that normal launch may require the older library. Offer compatibility mode where supported and a separate dependency review. A marker alone never blocks a normal attempt. |
| `dlopen(): error loading libfuse.so.2` but the host probe succeeds | Report a loader failure. Compare architecture, execution context, loader search paths and dependent libraries. Offer extraction. Do not loop through reinstalls. |
| `/dev/fuse` absent or denied, helper missing, mount denied | Distinguish device access, helper discovery and policy. Offer extraction. Installing the legacy library cannot grant mount access. |
| Only a generic FUSE message or ambiguous early exit | Show a neutral failure with available checks. Let the user choose a retry. Avoid attributing failures to a specific package. |
| Extraction unavailable, temporary storage full, read-only or `noexec` | Explain the failed prerequisite. Offer a reviewed normal launch if feasible or another build. Never silently extract a full tree to a shared location. |
| Payload started and failed, sandbox or display error | Keep the application error separate. Never append `--no-sandbox` or retry a second launch automatically. |

A downloaded program controls its output. Treat even an exact match as a suggestion, never authorization. Record a bounded diagnostic category and the failing stage. Keep raw output, user paths, environment values, update URLs and tokens out of persistent activity, desktop notifications and telemetry.

### Running without FUSE

Use the [documented option](https://docs.appimage.org/user-guide/troubleshooting/fuse.html) `--appimage-extract-and-run` for a reviewed Type 2 image with evidence of support. It starts the runtime, extracts the payload, runs `AppRun` and normally removes the extracted tree afterward. It is execution with the user's access. It offers no sandbox. Old or custom runtimes may ignore the option or pass it to the application.

- Prefer normal launch for speed, lower disk use and fidelity. Offer **Run without FUSE** as a deliberate alternative. If a normal attempt failed, require another click. Never assume that an early exit means the application did nothing.
- Prefer the option over `APPIMAGE_EXTRACT_AND_RUN=1`. The variable can reach descendants and some older builds only recognize the option. Do not set it session-wide or combine both. Provide a per-installation preference after a successful user trial and make it easy to reset. Recheck on every replacement.
- Use a fresh private `0700` directory per invocation on an executable, writable filesystem. Pass a short absolute `TMPDIR` only to that child. The reviewed runtimes derive a repeatable subdirectory from content. Concurrent launches must not share it. Clear ambient runtime overrides such as `TARGET_APPIMAGE`, `FUSERMOUNT_PROG`, `NO_CLEANUP` and extraction settings in the child environment. Verify nested applications and document any inheritance tradeoffs.
- Budget for full expansion, concurrent runs and staging. Compressed size is insufficient to predict free space. Limit inspection separately. Defer compatibility mode if the working area cannot be secured. The runtime controls extraction and may create more data than predicted.
- A supervisor must survive the store window. Preserve the run directory while in use. On abnormal exit, only reclaim a verified Koi-owned temporary directory with no live lease or mounts. If uncertain, defer cleanup. Never sweep `/tmp`, other managers' directories or application data.
- Exclude automatic manual unpacking of unsupported runtimes from the first delivery. Directly invoking an extracted `AppRun` introduces link handling, path confinement, environment emulation, portable data and lifecycle risks. A separately reviewed implementation would need its own compatibility tests.

### Optional repair

The core feature must work offline with no FUSE package change. On trixie amd64, only propose **Review legacy FUSE support** when a matching library is unavailable and the image plausibly needs it. Show the concrete package, version, architecture, dependencies and system scope. Use Koi's PackageKit simulation and normal authorization path. Reject removals, downgrades, untrusted candidates, unexpected plan changes or attempts to displace the active FUSE stack. If the package is present but unusable, diagnose instead of reinstalling it.

Keep a separate queue item, explicit approval and cancellation. Recheck the environment after success. Do not automatically start the image or remove the system library when an app is removed. Other programs may depend on it. Without a candidate, network or authorization, retain the local review and any available compatibility option.
