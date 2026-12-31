#!/usr/bin/bash
# Disassemble the user's executable. usage: tools/gd.sh <address> [count]
cd "$(dirname "$0")/.." && exec toolchain/venv/Scripts/python.exe tools/recomp/guestdis.py "GAME/Dynasty Warriors 6/DW6_WIN.exe" build/analysis.json "$@"
