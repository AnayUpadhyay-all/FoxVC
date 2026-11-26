#!/usr/bin/env bash
# FoxVC People Registry Launcher
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FOXVC_ROOT="$(cd "$DIR/../.." && pwd)"

export PYTHONPATH="$FOXVC_ROOT:$PYTHONPATH"
cd "$DIR"

echo "🦊 Launching FoxVC People Registry Server..."
python3 -m engine.cli run "$DIR/server.fox"
