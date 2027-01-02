"""Exercise the history checker against disposable Git repositories."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

CHECKER = Path(__file__).resolve().with_name("history.py")


class HistoryTests(unittest.TestCase):
    def git(self, *args):
        return subprocess.check_output(["git", *args], cwd=self.repo, env=self.env,
                                       text=True).strip()

    def commit(self, title, **files):
        for path, content in files.items():
            file = self.repo / path
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(content)
        self.git("add", ".")
        self.git("commit", "-qm", title)
        return self.git("rev-parse", "HEAD")

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.repo = Path(folder.name)
        # Keep inherited Git paths, signing settings and hooks out of the fixtures.
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        self.env.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull)
        self.git("init", "-q", "-b", "main")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.org")
        url = "https://github.com/BluestYellow/koi-store/releases/tag/v1.0.0"
        self.files = {
            "CMakeLists.txt": "project(KoiStore VERSION 1.0.0 LANGUAGES CXX)\n",
            "CHANGELOG.md": f"## Unreleased\n\n## [1.0.0]({url}) - 2027-01-01\n",
            "README.md": f"[Download 1.0.0]({url})\n",
            "packaging/changelog.Debian.in": (
                "koi-store (@PROJECT_VERSION@-@CPACK_DEBIAN_PACKAGE_RELEASE@) trixie; urgency=medium\n"
            ),
            "packaging/org.koi.Store.metainfo.xml": (
                '<component><releases><release version="1.0.0" date="2027-01-01">'
                f"<url>{url}</url></release></releases></component>\n"
            ),
        }
        self.base = self.commit("Initial snapshot", **self.files)

    def check(self, error=None):
        run = subprocess.run([sys.executable, CHECKER, "--base", self.base],
                             cwd=self.repo, env=self.env, capture_output=True, text=True)
        if error is None:
            self.assertEqual(run.returncode, 0, run.stderr)
        else:
            self.assertNotEqual(run.returncode, 0, run.stdout)
            self.assertIn(error, run.stderr)

    def test_branch_and_reachable_reference(self):
        self.git("switch", "-qc", "topic")
        self.commit(f"fix: preserve settings from {self.base[:8]}", settings="yes\n")
        self.git("switch", "-q", "main")
        self.git("merge", "--no-ff", "-qm", "fix: integrate settings", "topic")
        self.check()

    def test_version_change_outside_release(self):
        changed = self.files["CMakeLists.txt"].replace("1.0.0", "1.1.0")
        self.commit("feat: change version", **{"CMakeLists.txt": changed})
        self.check("Reserve version changes")

    def test_merge_title(self):
        self.git("switch", "-qc", "topic")
        self.commit("fix: update settings", settings="yes\n")
        self.git("switch", "-q", "main")
        self.git("merge", "--no-ff", "-qm", "Merge topic", "topic")
        self.check("Conventional Commit")

    def test_local_only_reference(self):
        self.git("switch", "-qc", "local")
        local = self.commit("docs: draft release", draft="1\n")
        self.git("switch", "-q", "main")
        self.commit(f"docs: add guide\n\nAdapt notes from {local[:7]}.", guide="1\n")
        self.check("Unreachable commit")

    def test_repeated_merge_patch_on_parallel_branch(self):
        self.git("switch", "-qc", "fixes")
        self.commit("fix: adjust focus", focus="1\n")
        self.commit("fix: wrap warnings", warnings="1\n")
        self.git("switch", "-q", "main")
        self.git("merge", "--no-ff", "-qm", "fix: integrate review fixes", "fixes")
        self.git("switch", "-qc", "parallel", self.base)
        self.commit("fix: adjust review", focus="1\n", warnings="1\n")
        self.git("switch", "-q", "main")
        self.git("merge", "--no-ff", "-qm", "fix: integrate parallel work", "parallel")
        self.check("Duplicate patch")

    def test_release_merge_preserves_the_version_from_its_second_parent(self):
        self.git("switch", "-qc", "release")
        files = {path: text.replace("1.0.0", "1.1.0") for path, text in self.files.items()}
        self.commit("chore(release): prepare Koi Store 1.1.0", **files)
        self.git("switch", "-q", "main")
        self.git("merge", "--no-ff", "-qm", "chore(release): publish Koi Store 1.1.0", "release")
        self.check()

    def test_stale_version_badge(self):
        readme = self.files["README.md"] + "[![Version 0.1.0](badge)](old)\n"
        self.commit("docs: add badge", **{"README.md": readme})
        self.check("README.md")

    def test_debian_template_uses_project_version(self):
        self.commit("fix: hardcode old version", **{"packaging/changelog.Debian.in": "koi-store (0.9.0-1)\n"})
        self.check("packaging/changelog.Debian.in")

    def test_inconsistent_release_metadata(self):
        for path in ("CHANGELOG.md", "README.md", "packaging/org.koi.Store.metainfo.xml"):
            with self.subTest(path=path):
                self.git("switch", "-q", "--detach", self.base)
                self.commit("docs: update version", **{path: self.files[path].replace("1.0.0", "1.1.0")})
                self.check(path)


if __name__ == "__main__":
    unittest.main()
