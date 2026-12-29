#!/usr/bin/env bash
set -euo pipefail

echo "==================================================="
echo "  HaloDial Companion Installer (macOS / Linux)"
echo "==================================================="
echo ""
echo "Your HaloDial clock, weather, WiZ lights, and USB"
echo "media/volume keys already work without this app."
echo ""
echo "This installer adds:"
echo "  - Live song title and artist on the Media screen"
echo "  - Exact master volume % and mute sync"
echo "  - Automatic background start on login"
echo ""
echo "Source: https://github.com/debashish2584/halodial"
echo ""
read -r -p "Download and install HaloDial Media Bridge? (y/N): " CONSENT
if [[ "${CONSENT,,}" != "y" ]]; then
  echo "Cancelled. No changes were made."
  exit 0
fi

DIR="$HOME/.halodial"
mkdir -p "$DIR"
PY="$(command -v python3 || true)"
if [[ -z "$PY" ]]; then
  echo "python3 not found. Please install Python 3 and retry."
  exit 1
fi

echo "[1/3] Downloading halodial_media_bridge.py from GitHub..."
curl -fsSL "https://raw.githubusercontent.com/debashish2584/halodial/main/tools/halodial_media_bridge.py" \
  -o "$DIR/halodial_media_bridge.py"
chmod +x "$DIR/halodial_media_bridge.py"

echo "[2/3] Installing pyserial..."
"$PY" -m pip install --user --quiet pyserial || "$PY" -m pip install --break-system-packages --quiet pyserial

OS="$(uname -s)"
if [[ "$OS" == "Darwin" ]]; then
  echo "[3/3] Setting up macOS LaunchAgent..."
  PLIST="$HOME/Library/LaunchAgents/com.halodial.bridge.plist"
  mkdir -p "$HOME/Library/LaunchAgents"
  cat > "$PLIST" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>Label</key><string>com.halodial.bridge</string>
  <key>ProgramArguments</key><array><string>$PY</string><string>$DIR/halodial_media_bridge.py</string></array>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
</dict></plist>
EOF
  launchctl unload "$PLIST" 2>/dev/null || true
  launchctl load "$PLIST"
  echo "Done! Tip: install 'nowplaying-cli' via Homebrew for live track titles."
else
  echo "[3/3] Setting up Linux systemd user service..."
  UNIT_DIR="$HOME/.config/systemd/user"
  mkdir -p "$UNIT_DIR"
  cat > "$UNIT_DIR/halodial-bridge.service" <<EOF
[Unit]
Description=HaloDial Media Bridge
After=default.target

[Service]
ExecStart=$PY $DIR/halodial_media_bridge.py
Restart=always
RestartSec=3

[Install]
WantedBy=default.target
EOF
  systemctl --user daemon-reload
  systemctl --user enable --now halodial-bridge.service
  echo "Done! Tip: ensure 'playerctl' and 'pactl' are installed for track titles & volume."
fi
