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
    -Iinclude -Iapps/maps tests/host/maps/buildings_verify.c tests/host/maps/gl_verify.c apps/maps/buildings.c apps/maps/map_gl.c -lm \
    -o build/maps-host/buildings_verify
build/maps-host/buildings_verify
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Iinclude -Iapps/maps tests/host/maps/gnss_verify.c apps/maps/nmea.c -lm -o build/maps-host/gnss_verify
build/maps-host/gnss_verify
# Retain just the fix handler and its dependencies from the UI translation unit.
case $(uname) in
    Darwin) discard=-Wl,-dead_strip ;;
    *) discard=-Wl,--gc-sections ;;
esac
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections "$discard" -Iinclude -Iapps/maps tests/host/maps/switch_verify.c \
    apps/maps/nmea.c apps/maps/nav.c apps/maps/atlas.c apps/maps/replay.c apps/maps/routing.c \
    -lm -o build/maps-host/switch_verify
build/maps-host/switch_verify
# Exercise the city renderer's private order/validation paths with an in-memory disk.
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections "$discard" -Iinclude -Iapps/maps tests/host/maps/city_verify.c \
    apps/maps/sd_stream.c -lm -o build/maps-host/city_verify
build/maps-host/city_verify
# Simulate the cooperative worker, including a foreground request during inflate.
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
    -Iinclude -Iapps/maps tests/host/maps/zip_verify.c -o build/maps-host/zip_verify
build/maps-host/zip_verify

${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude -Iapps/maps tests/host/maps/zip_view_verify.c apps/maps/view.c -lm -o build/maps-host/zip_view_verify
build/maps-host/zip_view_verify

${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined \
    -Iinclude -Iapps/maps tests/host/maps/bookmark_verify.c apps/maps/saved.c -o build/maps-host/bookmark_verify
build/maps-host/bookmark_verify

${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Iinclude -Iapps/maps tests/host/maps/jp_walk_verify.c apps/maps/jp_walk.c -lm -o build/maps-host/jp_walk_verify
build/maps-host/jp_walk_verify
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Iinclude -Iapps/maps tests/host/maps/jp_find_verify.c -lm -o build/maps-host/jp_find_verify
build/maps-host/jp_find_verify

${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude -Iapps/maps tests/host/maps/jp_reader_verify.c apps/maps/jp_walk.c -lm -o build/maps-host/jp_reader_verify
build/maps-host/jp_reader_verify

if [ -n "${CZ_MAPS_WALK_DIR:-}" ]; then
    ${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude -Iapps/maps tests/host/maps/jp_long_verify.c -lm -lz -o build/maps-host/jp_long_verify
    build/maps-host/jp_long_verify "$CZ_MAPS_WALK_DIR"
fi

${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -DCZ_MAP_PLACES_HOST -Iinclude -Iapps/maps tests/host/maps/guidance_verify.c apps/maps/steps.c -lm -o build/maps-host/guidance_verify
build/maps-host/guidance_verify
sh tests/host/maps/search_run.sh
