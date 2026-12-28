#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
mkdir -p build/maps-host
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DCZ_MAP_PLACES_HOST -Iinclude -Iapps/maps tests/host/maps/test_*.c apps/maps/atlas.c \
    apps/maps/nmea.c apps/maps/replay.c apps/maps/nav.c \
    apps/maps/places.c apps/maps/routing.c apps/maps/steps.c apps/maps/view.c apps/maps/vector_cpu.c -lm -o build/maps-host/test
build/maps-host/test "$@"
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Iinclude -Idrivers/vc tests/host/maps/qpu_verify.c apps/maps/view.c -lm -o build/maps-host/qpu_verify
build/maps-host/qpu_verify ${CZ_MAPS_BOXES:+"$CZ_MAPS_BOXES"} ${CZ_MAPS_STREETS:+"$CZ_MAPS_STREETS"} ${CZ_MAPS_NORTH:+"$CZ_MAPS_NORTH"}
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DCZ_MAP_SD_TRIAL -Iinclude -Iapps/maps tests/host/maps/buildings_verify.c tests/host/maps/gl_verify.c apps/maps/buildings.c apps/maps/map_gl.c -lm \
    -o build/maps-host/buildings_verify
build/maps-host/buildings_verify
