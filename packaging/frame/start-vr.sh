#!/bin/sh
# Starts ngPlayer in VR on the Steam Frame (the Steam entry "ngPlayer" runs this script; SteamVR is started by Steam).
cd "$(dirname "$0")"
export XDG_RUNTIME_DIR=/run/user/1000
export XR_RUNTIME_JSON=/opt/steamvr/steamxr_linuxarm64.json
export WAYLAND_DISPLAY=gamescope-0
export SDL_VIDEODRIVER=wayland
pkill -x ngplayer 2>/dev/null
# Steam leaves the SteamVR dashboard in front after the start: hide it a few times while the player comes up
# (uses Steam's debug port; without it this is skipped silently)
( for t in 3 2 2 3; do sleep $t; timeout 15 python3 ./cef-call.py "Promise.resolve(SteamClient.OpenVR.VROverlay.HideDashboard()).then(v=>1)" >/dev/null 2>&1; done ) &
exec ./ngplayer --vr "$@" > vr.log 2>&1
