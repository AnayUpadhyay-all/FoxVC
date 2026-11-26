#!/usr/bin/env bash
# FoxVC 0.7.1 Titan • 3D Warp Flight Arena Launcher
set -e

PORT=5050
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/titan3d" && pwd)"

echo "================================================================="
echo "   🦊 FOXVC 0.7.1 TITAN • 3D WARP FLIGHT ARENA 🚀"
echo "================================================================="
echo "Launching 3D Hardware-Accelerated Space Combat Game on port $PORT..."

# Start local web server in background if not already running
if ! ss -tuln | grep -q ":$PORT "; then
    python3 -m http.server $PORT --directory "$DIR" >/dev/null 2>&1 &
    SERVER_PID=$!
    echo "⚡ 3D Game Server online (PID: $SERVER_PID)"
    sleep 0.5
else
    echo "⚡ 3D Game Server already active on port $PORT"
fi

URL="http://localhost:$PORT"
echo "🌐 Game URL: $URL"

# Open Firefox if available on display
if [ -n "$DISPLAY" ] || [ -n "$WAYLAND_DISPLAY" ]; then
    echo "🎮 Opening game in browser window..."
    firefox "$URL" >/dev/null 2>&1 &
fi

echo "================================================================="
echo "Controls:"
echo "  • Mouse or W/A/S/D / Arrows : Steer 3D Starfighter"
echo "  • Left Click or Spacebar     : Fire Dual Plasma Lasers"
echo "  • Shift Key                  : Hyper-Warp Boost (Instant 3x Speed)"
echo "================================================================="
