# Reproducing AppImage startup failures

This offline experiment supports the [FUSE study](appimage-fuse.md). It exercises two upstream runtimes with a custom test payload. It does not exercise Koi or a real desktop application.

## Results

Both environments exposed the FUSE 3 library and helper files. Neither exposed `/dev/fuse`. The only difference within each pair was the visibility of `libfuse.so.2`.

| Runtime | Legacy library | Normal launch | Extraction option | Extraction variable |
| --- | --- | --- | --- | --- |
| AppImageKit 13 | Absent | Loader error for `libfuse.so.2`, exit 1 | Pass | Pass |
| AppImageKit 13 | Present | Device missing, exit 127 | Pass | Pass |
| Static Type 2 | Absent | Helper warning and missing device, exit 127 | Pass | Pass |
| Static Type 2 | Present | Helper warning and missing device, exit 127 | Pass | Pass |

Pass means the synthetic `AppRun` printed its marker, received zero arguments, saw `APPDIR` and exited with status 0. All four direct runs failed before that marker. The static runtime also reported no suitable helper in the namespace. This setup does not isolate the helper's contribution to the mount failure.

Both images allowed byte-for-byte desktop metadata reads in mode `0644`. With the execution bit still clear, even extraction by the runtime failed to start. Setting `TMPDIR` to a regular file caused extraction to fail with exit 127 for both. Keeping only 20 bytes of SquashFS after the runtime caused the external reader to reject both images.

The results establish two different failure stages and a working alternative for these builds. They do not measure the success rate of third-party applications. A successful normal mount, graphical startup, storage pressure and long-lived child processes still need a disposable FUSE-enabled desktop test.

## Reproduction

Use a regular account on disposable Debian 13 amd64 with Bash, bubblewrap, user namespaces, coreutils, dash, fuse3, libfuse2t64 and squashfs-tools 4.6.1. The test machine used a locally unpacked Debian `squashfs-tools` package verified against APT's SHA-256 metadata. Put its `usr/bin` directory on the test shell's search path if needed. The test does not install anything.

Supply both trusted runtime inputs in a private directory. The [obsolete release 13](https://github.com/AppImage/AppImageKit/releases/tag/13) asset is `obsolete-runtime-x86_64`. The [continuous build](https://github.com/AppImage/type2-runtime/releases/tag/continuous) asset is `runtime-x86_64`, built from `fedfad51acc2860b2916a1eef32ba4a500ff31ef`. The continuous URL changes. The checks below identify the exact inputs, including a locally recorded digest for the older asset. They do not certify publisher identity. If an asset changes, document a new comparison separately. Never substitute a personal download or run either fixture outside the isolated environment.

Set `RUNTIME_DIR` to the absolute input directory. Run the following Bash block from the repository root. It keeps the generated fixtures under `build/`. Each launch has a private temporary filesystem, no home, session bus, host device or network access, and only the listed read-only files.

```bash
set -euo pipefail
: "${RUNTIME_DIR:?Set RUNTIME_DIR to the absolute runtime directory}"
test "$(id -u)" != 0
reader=$(command -v unsquashfs)
mkdir -p build
work=$(mktemp -d "$PWD/build/appimage-lab.XXXXXXXX")
cd "$work"
cp "$RUNTIME_DIR/obsolete-runtime-x86_64" legacy
cp "$RUNTIME_DIR/runtime-x86_64" static
sha256sum -c - <<'DIGESTS'
328e0d745c5c6817048c27bc3e8314871703f8f47ffa81a37cb06cd95a94b323  legacy
617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46  static
DIGESTS

mkdir appdir
cat >appdir/AppRun <<'APP'
#!/bin/sh
printf 'PAYLOAD argc=%s APPDIR=%s\n' "$#" "${APPDIR:+yes}"
APP
chmod 755 appdir/AppRun
printf '[Desktop Entry]\nType=Application\nName=Demo\nExec=Demo\n' >appdir/demo.desktop
mksquashfs appdir demo.sqfs -noappend -processors 1 -no-progress -quiet -comp gzip

lib=/lib/x86_64-linux-gnu
base=(timeout 8 bwrap --unshare-all --die-with-parent --new-session --clearenv
      --setenv PATH /bin --setenv HOME /tmp --tmpfs /tmp --chdir /tmp
      --proc /proc --dev /dev --ro-bind /usr/bin/dash /bin/sh
      --ro-bind /usr/bin/fusermount3 /bin/fusermount3 --symlink fusermount3 /bin/fusermount
      --ro-bind "$lib/ld-linux-x86-64.so.2" /lib64/ld-linux-x86-64.so.2
      --ro-bind "$reader" /bin/unsquashfs)
for so in libc.so.6 libdl.so.2 libpthread.so.0 libz.so.1 libm.so.6 liblzma.so.5 \
          liblzo2.so.2 liblz4.so.1 libzstd.so.1 libxxhash.so.0 librt.so.1 libfuse3.so.4
do
    base+=(--ro-bind "$lib/$so" "$lib/$so")
done

for rt in legacy static
do
    cat "$rt" demo.sqfs >fixture
    chmod 644 fixture
    box=("${base[@]}" --ro-bind "$PWD/fixture" /image)
    offset=$(stat -c %s "$rt")
    read_entry=(/bin/unsquashfs -processors 1 -o "$offset" -no-wildcards -cat)
    "${box[@]}" -- "${read_entry[@]}" /image demo.desktop | cmp - appdir/demo.desktop
    head -c "$((offset + 20))" fixture >short
    if "${box[@]}" --ro-bind "$PWD/short" /short -- "${read_entry[@]}" /short demo.desktop
    then exit 1
    fi
    if "${box[@]}" -- /image --appimage-extract-and-run
    then exit 1
    fi
    chmod 755 fixture
    if "${box[@]}" --setenv TMPDIR /bin/sh -- /image --appimage-extract-and-run
    then exit 1
    fi
    for abi in absent present
    do
        run=("${box[@]}")
        if [ "$abi" = present ]
        then run+=(--ro-bind "$lib/libfuse.so.2" "$lib/libfuse.so.2")
        fi
        echo "$rt $abi"
        rc=0
        "${run[@]}" -- /image >direct.log 2>&1 || rc=$?
        cat direct.log
        echo "Normal exit $rc"
        if grep -q PAYLOAD direct.log; then exit 1; fi
        if [ "$rt-$abi" = legacy-absent ]
        then
            test "$rc" = 1
            grep -Fq 'error loading libfuse.so.2' direct.log
        else
            test "$rc" = 127
            grep -Fq 'device not found' direct.log
        fi
        marker='PAYLOAD argc=0 APPDIR=yes'
        "${run[@]}" -- /image --appimage-extract-and-run | grep -Fx "$marker"
        "${run[@]}" --setenv APPIMAGE_EXTRACT_AND_RUN 1 -- /image | grep -Fx "$marker"
    done
done
chmod 644 fixture
```

The test knows the exact runtime length because it constructs the file. Production code needs to validate the ELF and SquashFS boundaries independently. The command-line options for passive reads are documented in the [Debian unsquashfs manual](https://manpages.debian.org/trixie/squashfs-tools/unsquashfs.1.en.html).
