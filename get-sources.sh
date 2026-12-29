#!/usr/bin/env bash
# Fetches the two projects this port is built on, at the versions it was made for, and adds the port's few changes to them.
set -euo pipefail
cd "$(dirname "$0")"
get() {   # folder, commit
  [ ! -e "$1" ] || { echo "$1 is there already"; return; }
  git init -q "$1"
  git -C "$1" fetch -q --depth 1 "https://github.com/jeff-strutb/$1.git" "$2"
  git -C "$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
  [ ! -f "port/$3" ] || git -C "$1" apply "../port/$3"
  echo "$1: ready"
}
get chronotrigger 6d93df15b912eeabc3578f2ea8a1f65c8b05f310 print.patch     # version 1.3
get nativeshvc c5875269496100a087ddd9d6011e4a7a827121a1 none              # version 6.41.1
