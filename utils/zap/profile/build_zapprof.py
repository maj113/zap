#!/usr/bin/env python3
"""ZapProfile: compiles zapprof.cpp into OUT (default: zapprof.exe beside it) with the bootstrap clang-cl."""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import msvc  # noqa: E402  utils/zap/msvc.py

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "zapprof.exe")
env = msvc.msvc_environment()
subprocess.run([os.path.join(msvc.BOOTSTRAP, "clang-cl.exe"), "/nologo", "/O2", "/EHsc", "/std:c++20", "/W3", "/D_CRT_SECURE_NO_WARNINGS",
                os.path.join(HERE, "zapprof.cpp"), "/Fe" + out, "/Fo" + out + ".obj", "/link", "dbghelp.lib",
                "ntdll.lib"], env=env, check=True)
os.remove(out + ".obj")
