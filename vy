#!/usr/bin/env python3
"""vy: apps for VayuOS, and its boards, from this computer (vy --help)."""
import os
import runpy
import sys

tool = os.path.join(os.path.dirname(os.path.realpath(__file__)), "tools", "vy")
sys.argv[0] = tool
runpy.run_path(tool, run_name="__main__")
