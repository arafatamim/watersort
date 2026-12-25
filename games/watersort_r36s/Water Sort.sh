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

source $controlfolder/control.txt
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR=/$directory/ports/watersort
cd $GAMEDIR || exit 1

> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

export LD_LIBRARY_PATH="$GAMEDIR/libs.${DEVICE_ARCH}:$LD_LIBRARY_PATH"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"

# The game needs full clock speeds to hold 60 frames a second. EmulationStation
# leaves these writable for the ports it launches; put back what was set.
saved=()
for governor in /sys/class/devfreq/*.gpu/governor /sys/class/devfreq/dmc/governor \
	/sys/devices/system/cpu/cpufreq/policy0/scaling_governor; do
	if [ -w "$governor" ]; then
		saved+=("$governor $(cat "$governor")")
		echo performance >"$governor"
	fi
done
restore() {
	for entry in "${saved[@]}"; do
		echo "${entry#* }" >"${entry% *}"
	done
}
trap restore EXIT
trap 'exit 1' INT TERM HUP

chmod +x "./watersort.${DEVICE_ARCH}"
$GPTOKEYB2 "watersort.${DEVICE_ARCH}" &
pm_platform_helper "$GAMEDIR/watersort.${DEVICE_ARCH}"
./watersort.${DEVICE_ARCH}

pm_finish
