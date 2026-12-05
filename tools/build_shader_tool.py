#!/usr/bin/env python3
"""Builds the shader tool the game folder's preparation runs (prepare/prepare.cpp, the Shaders stage): this
repository's tools/shader_tool (the extraction of the game's shaders, and Ryujinx's shader translator, MIT, from the
DLLs in third_party/ryubing), compiled ahead of time into one native executable (.NET NativeAOT, so no .NET is
needed where it runs). It is run as
    spirv_harness --prepare <romfs> <analysis/main.bin> --out <work> --spirv <game folder>/spirv --jobs N --no-val

Taken from ACNHRecomp-Importer v1.0.7 (tools/build_shader_tool.py, MIT, same author), building this checkout's
harness instead of a separate one.

usage: build_shader_tool.py <rid> <dest folder> [Project Horizons checkout (default: this one)]
  rid: linux-x64, win-x64, osx-arm64, linux-bionic-arm64 (Android: the NDK's clang on PATH, ANDROID_NDK_ROOT set)
Needs the .NET 10 SDK. Nothing of Ryubing is downloaded: the translator is third_party/ryubing's DLLs.
"""
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def copy_dotnet_notices(repo, rid, dest):
    """The licence and third-party notices of .NET's NativeAOT runtime, compiled into the tool: from the NuGet package
    ILC's response file says it was taken from (microsoft.netcore.app.runtime.nativeaot.<rid>/<version>)."""
    rsp = os.path.join(repo, "private", "build", "spirv_harness", "obj", "SpirvHarness", "Release", "net10.0", rid,
                       "native", "spirv_harness.ilc.rsp")
    packs = set()
    if os.path.exists(rsp):
        with open(rsp, encoding="utf-8-sig") as f:
            packs = set(re.findall(r'^(?:-r|--reference)[: ]"?(.+?[\\/]microsoft\.netcore\.app\.runtime\.nativeaot\.'
                                   r'[^\\/]+[\\/][^\\/]+)[\\/]', f.read(), re.M | re.I))
    missing = [] if len(packs) == 1 else [f"one runtime package in {rsp} ({len(packs)} found)"]
    for pack in packs if not missing else ():
        for name, to in (("LICENSE.TXT", "LICENSE-dotnet.txt"),
                         ("THIRD-PARTY-NOTICES.TXT", "THIRD-PARTY-NOTICES-dotnet.txt")):
            src = os.path.join(pack, name)
            if os.path.isfile(src):
                shutil.copyfile(src, os.path.join(dest, to))
                print("licence of .NET:", src)
            else:
                missing.append(src)
    if not missing:
        return
    if rid.startswith("linux"):  # the layout is known there (bionic too)
        sys.exit("ERROR: .NET's licence texts were not found: " + ", ".join(missing))
    if os.environ.get("GITHUB_ACTIONS"):
        print("::warning::the shader tool is packaged without .NET's licence texts")
    print("WARNING: .NET's licence texts were not found, add them before a release:", ", ".join(missing), flush=True)


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    rid, dest = sys.argv[1:3]
    repo = os.path.abspath(sys.argv[3] if len(sys.argv) == 4 else HERE)
    out = os.path.join(repo, "private", "build", f"shader-tool-{rid}")
    cmd = ["dotnet", "publish", os.path.join(repo, "tools", "shader_tool", "SpirvHarness.csproj"),
           "-c", "Release", "-r", rid, "-p:PublishAot=true", "-p:InvariantGlobalization=true",
           "-p:DebugType=none", "-p:StripSymbols=true", "-o", out]
    if "bionic" in rid:
        cmd += ["-p:DisableUnsupportedError=true", "-p:PublishAotUsingRuntimePack=true"]
    print(" ".join(cmd), flush=True)
    # MSBuild takes environment variables as properties, names in any case: the release workflow's VERSION (v0.11.0)
    # would become the packages' Version, which NuGet's restore refuses ("not a valid version string")
    env = {k: v for k, v in os.environ.items() if k.upper() not in ("VERSION", "VERSIONPREFIX", "VERSIONSUFFIX",
                                                                      "PACKAGEVERSION", "CONFIGURATION", "PLATFORM")}
    env["DOTNET_CLI_TELEMETRY_OPTOUT"] = "1"
    subprocess.check_call(cmd, env=env)
    exe = "spirv_harness.exe" if rid.startswith("win") else "spirv_harness"
    os.makedirs(dest, exist_ok=True)
    shutil.copy2(os.path.join(out, exe), os.path.join(dest, exe))
    copy_dotnet_notices(repo, rid, dest)
    print("shader tool:", os.path.join(dest, exe), os.path.getsize(os.path.join(dest, exe)), "bytes")


if __name__ == "__main__":
    main()
