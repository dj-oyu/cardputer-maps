#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
out=build/maps-search-host
mkdir -p "$out"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Iinclude -Iapps/maps tests/host/maps/search_verify.c \
    $(case $(uname) in Darwin) echo -Wl,-dead_strip;; *) echo -Wl,--gc-sections;; esac) -lm -o "$out/search"
python3 -B tools/maps/search_test.py "$out/search"
if test "$#" -ge 2; then
    "$out/search" "$1" "$2" "東京駅" "とうきょうえき" "Tokyo Station" "札幌駅" "サッポロエキ" "Sapporo"
fi
