# AIAOMR 第三方依赖准备（不提交 third_party/）。
# 用法：python tools/fetch_deps.py（需要网络；已有文件会跳过）。
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TP = ROOT / "third_party"
CACHE = TP / "cache"

DOWNLOADS = {
    "include/nlohmann/json.hpp": "https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp",
    "include/toml++/toml.hpp": "https://raw.githubusercontent.com/marzer/tomlplusplus/v3.4.0/toml.hpp",
    "include/CLI/CLI11.hpp": "https://github.com/CLIUtils/CLI11/releases/download/v2.4.2/CLI11.hpp",
    "include/catch2/catch_amalgamated.hpp": "https://github.com/catchorg/Catch2/releases/download/v3.7.1/catch_amalgamated.hpp",
    "catch2/catch_amalgamated.cpp": "https://github.com/catchorg/Catch2/releases/download/v3.7.1/catch_amalgamated.cpp",
    "cache/opencv-4.10.0-windows.exe": "https://github.com/opencv/opencv/releases/download/4.10.0/opencv-4.10.0-windows.exe",
    "cache/curl-8.11.1.zip": "https://github.com/curl/curl/releases/download/curl-8_11_1/curl-8.11.1.zip",
}


def download(relative: str, url: str) -> Path:
    target = TP / relative
    if target.is_file() and target.stat().st_size > 0:
        return target
    target.parent.mkdir(parents=True, exist_ok=True)
    print(f"download {relative}")
    with urllib.request.urlopen(url, timeout=900) as response, target.open("wb") as out:
        shutil.copyfileobj(response, out)
    return target


def extract_zip(archive: Path, target: Path) -> None:
    if target.exists():
        return
    print(f"extract {archive.name} -> {target}")
    with zipfile.ZipFile(archive) as bundle:
        bundle.extractall(target)


def run(command: list[str], cwd: Path) -> None:
    print("run:", " ".join(command))
    subprocess.run(command, cwd=cwd, check=True)


def prepare_opencv() -> None:
    target = TP / "opencv"
    if (target / "build").is_dir():
        return
    archive = TP / "cache" / "opencv-4.10.0-windows.exe"
    target.mkdir(parents=True, exist_ok=True)
    print("extract opencv prebuilt")
    subprocess.run([str(Path.home() / ".local/bin/7za.exe"), "x", str(archive),
                    f"-o{target}", "-y"], check=True)


def build_curl() -> None:
    source_root = TP / "curl" / "src"
    if (TP / "curl" / "install" / "include" / "curl" / "curl.h").is_file():
        return
    if not source_root.is_dir():
        extract_zip(TP / "cache" / "curl-8.11.1.zip", source_root)
    source = next(source_root.glob("curl-*"))
    build = TP / "curl" / "build"
    run(["cmake", "-S", str(source), "-B", str(build), "-G", "Visual Studio 17 2022", "-A", "x64",
         "-DBUILD_SHARED_LIBS=OFF", "-DBUILD_CURL_EXE=OFF", "-DCURL_USE_SCHANNEL=ON",
         "-DHTTP_ONLY=ON", "-DCURL_USE_LIBSSH2=OFF", "-DCURL_USE_LIBPSL=OFF", "-DUSE_NGHTTP2=OFF",
         "-DCURL_ZLIB=OFF"], ROOT)
    run(["cmake", "--build", str(build), "--config", "Release", "--target", "libcurl"], ROOT)
    run(["cmake", "--install", str(build), "--config", "Release",
         "--prefix", str(TP / "curl" / "install")], ROOT)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--skip-opencv", action="store_true")
    parser.add_argument("--skip-curl", action="store_true")
    args = parser.parse_args()
    CACHE.mkdir(parents=True, exist_ok=True)
    for relative, url in DOWNLOADS.items():
        download(relative, url)
    if not args.skip_opencv:
        prepare_opencv()
    if not args.skip_curl:
        build_curl()
    print("deps ready:", TP)
    return 0


if __name__ == "__main__":
    sys.exit(main())
