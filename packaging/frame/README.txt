ngPlayer for the Steam Frame (VR)
=================================

Native ARM64 build of ngPlayer with an OpenXR panel (SteamVR). Not from the Steam store: this archive installs it
as a "non-Steam game" in your library.

Install (on the Frame, desktop mode or over ssh, Steam running):

    tar xzf ngPlayer-*-steam-frame-aarch64.tar.gz
    cd ngPlayer-frame
    sh install-frame.sh

Then put the headset on and start "ngPlayer" from the library. Remove it again with: sh install-frame.sh --remove

Controls: trigger = click, stick click or A/B/X/Y = right click, right stick up/down = scroll, grip held + stick left/right = size,
grip held + move = move the panel.

Needs: SteamOS on the Steam Frame with Steam running (the script uses Steam's debug port, which is on in the headset session).
GPL licence: see LICENSE.
