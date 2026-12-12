#!/usr/bin/env python3
"""ZapProfile: compiles zapprof.cpp into OUT (default: zapprof.exe beside it) with the recipe's host clang-cl."""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import build as recipe  # noqa: E402  utils/zap/build.py

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "zapprof.exe")
env = recipe.msvc_environment()
subprocess.run([os.path.join(recipe.BOOTSTRAP, "clang-cl.exe"), "/nologo", "/O2", "/EHsc", "/std:c++20", "/W3", "/D_CRT_SECURE_NO_WARNINGS",
                os.path.join(HERE, "zapprof.cpp"), "/Fe" + out, "/Fo" + out + ".obj", "/link", "dbghelp.lib",
                "ntdll.lib"], env=env, check=True)
os.remove(out + ".obj")
