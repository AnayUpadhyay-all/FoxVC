#!/usr/bin/env bash
# ============================================================================
# FoxVC Official Android (Termux) Local Installer (Pure C, Zero Python)
# Delegates to the unified Pure C installer in install.sh.
# ============================================================================
set -e

if [ -n "$TERMUX_VERSION" ] || [ -d "/data/data/com.termux" ]; then
    if command -v pkg >/dev/null 2>&1; then
        echo "📦 Checking Android Termux C toolchain (clang, git, make)..."
        pkg update -y || true
        pkg install -y clang git make || true
    fi
fi

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec bash "$SRC_DIR/install.sh"
