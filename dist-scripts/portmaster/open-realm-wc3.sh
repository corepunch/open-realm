#!/bin/bash

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/open-realm-wc3"
GAMEDATA="$GAMEDIR/gamefiles/warcraft-3"
cd "$GAMEDIR"
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

mkdir -p "$GAMEDIR/conf" "$GAMEDATA"

if [ ! -s "$GAMEDATA/War3.mpq" ]; then
  shopt -s nullglob nocaseglob
  ISOS=("$GAMEDIR"/gamefiles/*.iso)
  shopt -u nullglob nocaseglob
  if [ "${#ISOS[@]}" -gt 0 ]; then
    export DEVICE_ARCH
    export PATCHER_FILE="$GAMEDIR/tools/patchscript.sh"
    export PATCHER_GAME="Warcraft III"
    export PATCHER_TIME="10-20 minutes"
    export controlfolder
    "$ESUDO" chmod +x "$PATCHER_FILE" "$GAMEDIR/tools/isoextract.${DEVICE_ARCH}" "$GAMEDIR/tools/wc3setup.${DEVICE_ARCH}"
    if [ -f "$controlfolder/utils/patcher.txt" ]; then
      source "$controlfolder/utils/patcher.txt"
    else
      pm_show_error "This port requires the latest PortMaster. Please update PortMaster and try again." --title "PortMaster update required" --type warning
      exit 1
    fi
  fi
fi

if [ ! -s "$GAMEDATA/War3.mpq" ]; then
  pm_show_error "Copy your Warcraft III ISO files into gamefiles/, or install extracted 1.29 game data in gamefiles/warcraft-3/." --title "Game files missing" --type warning
  exit 1
fi

export LD_LIBRARY_PATH="$GAMEDIR/libs.${DEVICE_ARCH}:$GAMEDIR/ffmpeg.${DEVICE_ARCH}:$LD_LIBRARY_PATH"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export XDG_DATA_HOME="$GAMEDIR/conf"

$GPTOKEYB2 "openwarcraft3.${DEVICE_ARCH}" &
pm_platform_helper "$GAMEDIR/openwarcraft3.${DEVICE_ARCH}"

./openwarcraft3.${DEVICE_ARCH} -data "$GAMEDATA" \
  +set vid_native 1 +set vid_fullscreen 1 +set r_profile 0 +set r_vsync 0 +set r_render_scale 100 \
  +set r_unit_shadows 0 +set r_font_scale 1.25 +set cl_gamepad_nintendo 1 +set wc3_campaign_visibility unlocked \
  +set wc3_camera_default_distance 1250 +r_cursor 1

pm_finish
