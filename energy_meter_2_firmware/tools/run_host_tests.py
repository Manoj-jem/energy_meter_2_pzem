#!/usr/bin/env python3
"""
run_host_tests.py - build and run the host unit tests without PlatformIO's native platform.

`pio test -e native` is the normal way (needs g++ on PATH). This script does the same
job on a machine that only has Python: it uses g++ or clang++ if present, otherwise the
`ziglang` pip package (pip install ziglang), and downloads the three-file Unity test
library into .pio/unity on first use.

    python tools/run_host_tests.py
"""

import os
import shutil
import subprocess
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Keep the optional Zig compiler's caches alongside other build artifacts.
os.environ.setdefault("ZIG_GLOBAL_CACHE_DIR", os.path.join(ROOT, ".pio", "zig-global"))
os.environ.setdefault("ZIG_LOCAL_CACHE_DIR", os.path.join(ROOT, ".pio", "zig-local"))
UNITY_VERSION = "v2.6.0"
UNITY_FILES = ("unity.c", "unity.h", "unity_internals.h")
SOURCES = ["diag_core", "network_core"]


def find_compiler():
    for name in ("g++", "clang++"):
        if shutil.which(name):
            return [name], [shutil.which("gcc") or shutil.which("clang") or name]
    try:
        import ziglang  # noqa: F401
    except ImportError:
        sys.exit("No C++ compiler found. Install g++/clang++, or: pip install ziglang")
    return [sys.executable, "-m", "ziglang", "c++"], [sys.executable, "-m", "ziglang", "cc"]


def ensure_unity():
    folder = os.path.join(ROOT, ".pio", "unity")
    os.makedirs(folder, exist_ok=True)
    for name in UNITY_FILES:
        path = os.path.join(folder, name)
        if not os.path.isfile(path):
            url = "https://raw.githubusercontent.com/ThrowTheSwitch/Unity/%s/src/%s" % (UNITY_VERSION, name)
            print("fetching", url)
            urllib.request.urlretrieve(url, path)
    return folder


def run(cmd):
    result = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if result.returncode != 0:
        print(result.stdout)
    return result


def main():
    cxx, cc = find_compiler()
    unity = ensure_unity()
    out = os.path.join(ROOT, ".pio", "native")
    os.makedirs(out, exist_ok=True)

    unity_obj = os.path.join(out, "unity.o")
    if run(cc + ["-c", os.path.join(unity, "unity.c"), "-I", unity, "-o", unity_obj]).returncode:
        sys.exit("building Unity failed")

    exe = os.path.join(out, "test_core.exe" if os.name == "nt" else "test_core")
    build = cxx + ["-std=gnu++17", "-Wall", "-Wextra", "-Wno-nullability-completeness",
                   "-I", "include", "-I", unity, "-DUNIT_TEST"]
    build += ["src/%s.cpp" % name for name in SOURCES]
    build += ["test/test_core/test_core.cpp", unity_obj, "-o", exe]
    if run(build).returncode:
        sys.exit("build failed")

    if subprocess.run([exe], cwd=ROOT).returncode:
        sys.exit(1)

    # Compile the actual connection manager with deterministic hardware fakes.
    # Each scenario starts in a fresh process, like a clean device boot.
    network_exe = os.path.join(out, "test_network.exe" if os.name == "nt" else "test_network")
    build_network = cxx + ["-std=gnu++17", "-Wall", "-Wextra",
                           "-I", "test/test_network/fakes", "-I", "include",
                           "src/network.cpp", "src/network_core.cpp",
                           "test/test_network/test_network.cpp", "-o", network_exe]
    if run(build_network).returncode:
        sys.exit("network test build failed")
    scenarios = ("gsm_only", "wifi_preferred", "missing_ap", "mqtt_failure_and_failback",
                 "wifi_subscription_failure", "gsm_subscription_failure", "wifi_loss",
                 "clear_and_save_failure", "callback_bounds", "wifi_auth_diagnostics",
                 "wifi_dhcp_diagnostics", "wifi_diagnostic_rate_limit")
    for scenario in scenarios:
        if subprocess.run([network_exe, scenario], cwd=ROOT).returncode:
            sys.exit(1)


if __name__ == "__main__":
    main()
