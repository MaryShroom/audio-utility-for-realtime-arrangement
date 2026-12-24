#!/bin/sh
# Makes double-clicking a .aura file in the file manager open it in AURA.
# Usage:  packaging/install-file-association.sh /full/path/to/build-debug/aura
# Per user (no sudo). Run it again if you move the aura binary.
set -e
BIN=$(realpath "$1" 2>/dev/null) || { echo "Usage: $0 /path/to/aura"; exit 1; }
[ -x "$BIN" ] || { echo "$BIN is not an executable file"; exit 1; }

DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
mkdir -p "$DATA/mime/packages" "$DATA/applications"

cat > "$DATA/mime/packages/aura-project.xml" <<XML
<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
  <mime-type type="application/x-aura-project">
    <comment>AURA project</comment>
    <glob pattern="*.aura"/>
    <sub-class-of type="text/plain"/>
  </mime-type>
</mime-info>
XML

cat > "$DATA/applications/aura.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=AURA
Comment=Audio Utility for Realtime Arrangement
Exec="$BIN" %f
Terminal=false
Categories=AudioVideo;Audio;
MimeType=application/x-aura-project;
DESKTOP

update-mime-database "$DATA/mime"
command -v update-desktop-database >/dev/null && update-desktop-database "$DATA/applications" || true
xdg-mime default aura.desktop application/x-aura-project
echo "Done. Double-click a .aura file (log out and in if the file manager still shows the old program)."
