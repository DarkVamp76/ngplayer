#!/bin/sh
# Installs ngPlayer (VR) on a Steam Frame and adds it to the Steam library as a VR game.
# Run it from the unpacked folder on the Frame:   sh install-frame.sh        (remove again: sh install-frame.sh --remove)
# Steam must be running (it is, in the headset session): the entry is made through Steam's own debug port, the same way
# the "Add a non-Steam game" dialog does, so no Steam file is edited by hand.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
DEST="$HOME/ngplayer-vr"
NAME="${NG_SHORTCUT_NAME:-ngPlayer}"
CEF() { PAGE=SharedJSContext python3 "$DEST/cef-call.py" "$1"; }
if [ "$(uname -m)" != aarch64 ]; then echo "This package is for the Steam Frame (Linux ARM64); this machine is $(uname -m)." >&2; exit 1; fi
if [ "$1" = --remove ]; then
    if [ -f "$DEST/appid" ]; then CEF "SteamClient.Apps.RemoveShortcut($(cat "$DEST/appid"))" >/dev/null 2>&1 || true; fi
    rm -rf "$DEST"; echo "ngPlayer removed."; exit 0
fi
[ -f "$HERE/ngplayer" ] || { echo "ngplayer is not next to this script: unpack the whole archive first." >&2; exit 1; }
mkdir -p "$DEST"
# copy through temporary names: a running player cannot be overwritten in place
cp "$HERE/ngplayer" "$DEST/.ngplayer.new"; chmod +x "$DEST/.ngplayer.new"; mv -f "$DEST/.ngplayer.new" "$DEST/ngplayer"
cp "$HERE/start-vr.sh" "$HERE/cef-call.py" "$DEST/"; chmod +x "$DEST/start-vr.sh"
cp "$HERE/art/icon.png" "$DEST/ngplayer-icon.png"
echo "Files copied to $DEST"
if ! CEF "1" >/dev/null 2>&1; then
    echo "Steam is not reachable on its debug port (http://localhost:8080): start Steam (the headset session) and run this script again." >&2
    echo "The program is installed; start it by hand with: $DEST/start-vr.sh" >&2; exit 2
fi
[ -f "$DEST/appid" ] && CEF "SteamClient.Apps.RemoveShortcut($(cat "$DEST/appid"))" >/dev/null 2>&1 || true      # an older entry of this install
OUT=$(CEF "Promise.resolve(SteamClient.Apps.AddShortcut('$NAME', '$DEST/start-vr.sh', '$DEST', '')).then(v=>String(v))")
ID=$(printf '%s' "$OUT" | python3 -c 'import sys,json; print(json.load(sys.stdin)["result"]["result"]["value"])' 2>/dev/null || true)
case "$ID" in ''|*[!0-9]*) echo "Steam did not return an app id: $OUT" >&2; exit 3;; esac
echo "$ID" > "$DEST/appid"
CEF "Promise.resolve(SteamClient.Apps.SetShortcutName($ID, '$NAME')).then(v=>1)" >/dev/null           # (Steam names a new entry after the file)
CEF "Promise.resolve(SteamClient.Apps.SetShortcutIsVR($ID, true)).then(v=>1)" >/dev/null     # the entry starts as a VR game: no "Resume" detour through the dashboard
for UD in "$HOME"/.steam/steam/userdata/*/config; do            # the pictures of the library
    [ -d "$UD" ] || continue; mkdir -p "$UD/grid"
    cp "$HERE/art/wide.png" "$UD/grid/$ID.png"; cp "$HERE/art/hero.png" "$UD/grid/${ID}_hero.png"; cp "$HERE/art/capsule.png" "$UD/grid/${ID}p.png"
done
echo "Done: \"$NAME\" is in the library (app id $ID). Put the headset on and start it from there."
