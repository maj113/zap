"""The bootstrap compiler's bin directory and the MSVC developer environment, for the scripts that run the compiler
or linker themselves (the build tool finds both on its own)."""

import glob
import json
import os
import subprocess
import sys

# The Zap release that utils/zap/build/toolchain.json pins, where build.cmd fetches it
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "build", "toolchain.json"), encoding="utf-8") as f:
    BOOTSTRAP = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Zap-toolchain", json.load(f)["tag"], "bin")


def msvc_environment():
    """The x64 developer environment of the newest Visual Studio with the C++ tools (vcvars64.bat)."""
    # The installations' state files, as the build tool reads them (no vswhere).
    vcvars, newest = None, ()
    for state in glob.glob(os.path.join(os.environ["ProgramData"], "Microsoft", "VisualStudio", "Packages",
                                        "_Instances", "*", "state.json")):
        with open(state, encoding="utf-8-sig") as f:
            info = json.load(f)
        path = os.path.join(info.get("installationPath", ""), "VC", "Auxiliary", "Build", "vcvars64.bat")
        version = tuple(int(x) for x in info.get("installationVersion", "0").split(".") if x.isdigit())
        if os.path.exists(path) and version > newest:
            vcvars, newest = path, version
    if not vcvars:
        sys.exit("msvc: no Visual Studio with the x64 C++ tools (vcvars64.bat)")
    out = subprocess.run('"%s" >nul && set' % vcvars, shell=True, capture_output=True, text=True, check=True).stdout
    env = {}
    for line in out.splitlines():
        name, sep, value = line.partition("=")
        if sep:
            env[name] = value
    return env
