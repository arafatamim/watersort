#!/bin/bash
# Ports menu launcher for the R36S. Lives in /roms/ports beside the game's folder.
cd "$(dirname "$(readlink -f "$0")")/watersort-bloody" || exit 1

# Use the firmware's button layout for the built-in pad.
for db in /tmp/gamecontrollerdb.txt /opt/system/Tools/PortMaster/gamecontrollerdb.txt; do
	if [ -s "$db" ]; then
		export SDL_GAMECONTROLLERCONFIG_FILE="$db"
		break
	fi
done

# The game needs full clock speeds to draw 60 frames a second. EmulationStation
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

./watersort >log.txt 2>&1
