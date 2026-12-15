#!/usr/bin/env python3
"""ZapProfile: compiles zapprof.cpp into OUT (default: zapprof.exe beside it) with the bootstrap clang++."""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import msvc  # noqa: E402  utils/zap/msvc.py

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "zapprof.exe")
env = msvc.msvc_environment()
subprocess.run([os.path.join(msvc.BOOTSTRAP, "clang++.exe"), "-O2", "-std=c++20", "-fms-runtime-lib=static",
                "-D_CRT_SECURE_NO_WARNINGS", os.path.join(HERE, "zapprof.cpp"), "-o", out, "-fuse-ld=lld", "-ldbghelp",
                "-lntdll"], env=env, check=True)
