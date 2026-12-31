#!/bin/bash
# Builds the VST3 plugins and installs them into ~/Library/Audio/Plug-Ins/VST3.
#   ./build-vst3.sh                  all six
#   ./build-vst3.sh DrumDesigner     just the ones you name
set -euo pipefail
cd "$(dirname "$0")"

all=(PsrYm2413 PsrYm3806 Rhythmic6 PsrFmDrums Rhythmic6Drums DrumDesigner)
[ $# -gt 0 ] || set -- "${all[@]}"

targets=()
for name in "$@"; do
    case " ${all[*]} " in
        *" $name "*) targets+=("${name}_VST3") ;;
        *) echo "Unknown plugin: $name. Choose from: ${all[*]}" >&2; exit 1 ;;
    esac
done

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPSR_BUILD_PLUGIN=ON -DPSR_INSTALL_PLUGIN=ON
cmake --build build --target "${targets[@]}" -j "$(sysctl -n hw.ncpu)"
echo "Installed in ~/Library/Audio/Plug-Ins/VST3. Rescan plugins in your DAW."
