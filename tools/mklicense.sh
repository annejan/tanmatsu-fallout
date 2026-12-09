#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# Writes the licence file that goes into each app repository package (the
# engine and the two launcher apps): the overview (LICENSE), then the full
# text of every licence in the binary. The Sustainable Use License asks
# that its text travel with the program.
#   tools/mklicense.sh

set -euo pipefail
cd "$(dirname "$0")/.."

out=metadata/LICENSE
{
    cat LICENSE
    for f in LICENSES/*.txt; do
        id=$(basename "$f" .txt)
        printf '\n\n==============================================================================\n%s\n==============================================================================\n\n' "$id"
        cat "$f"
    done
} > "$out"
for app in apps/*/; do
    cp "$out" "$app/LICENSE"
done
echo "$out and apps/*/LICENSE: $(wc -c < "$out") bytes"
