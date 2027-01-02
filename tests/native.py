"""Reject an incomplete CTest configuration on the native runner."""
import json
import subprocess
import sys

required = {
    "engine", "appimages", "image-updates", "flatpak-lifecycle", "activation", "documentation", "desktop",
    "desktop-scaled", "packaged-store", "production-cli", "appstream-metadata",
    "desktop-entries", "file-location",
}
inventory = subprocess.check_output(
    ["ctest", "--test-dir", sys.argv[1], "--show-only=json-v1"], text=True
)
enabled = {
    test["name"]
    for test in json.loads(inventory)["tests"]
    if not any(prop["name"] == "DISABLED" and prop["value"] for prop in test["properties"])
}
missing = required - enabled
if missing:
    raise SystemExit("Missing or disabled tests: " + ", ".join(sorted(missing)))
