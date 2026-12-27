# Koi Store contributor guide

Use US English (en_US.UTF-8) in source, UI, docs, and commit messages. Keep the app native to Qt 6 and Cutefish. Read CONTRIBUTING.md before changing the release or branch workflow.

- Keep catalog I/O and transactions off the GUI thread. Preserve the installation, remote, architecture, and branch when acting on an app.
- Use argument arrays or library calls. Never pass package metadata to a shell, run the GUI as root, or collect passwords.
- Never delete app data, configuration, or shared temporary folders during cache cleanup. Add a regression test for any expansion of cleanup scope.
- Test with disposable files and simulated transactions. Do not change the developer's installed software to verify a feature.
- Keep generated files in build/. Run CTest and check the interface in both color schemes before release.
