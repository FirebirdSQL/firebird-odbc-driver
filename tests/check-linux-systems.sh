#!/bin/bash
# check-linux-systems.sh <driver>: checks that the driver loads on the Linux systems which
# the README lists, each in a container. Needs Docker.
set -u
driver=$(realpath "$1") || exit 1
systems=(ubuntu:24.04 ubuntu:26.04 debian:13 almalinux:10)

for name in GLIBC GLIBCXX; do
  echo "Newest $name it needs: $(objdump -T "$driver" | grep -oE "\b${name}_[0-9.]+" | sort -Vu | tail -1)"
done

# ldd -r also looks for every function, and for its version
check='
if command -v apt-get; then
  apt-get update && apt-get install -y unixodbc
else
  dnf install -y unixODBC
fi > /tmp/log 2>&1 || { cat /tmp/log; exit 1; }
result=$(ldd -r /driver.so 2>&1) || { echo "$result"; exit 1; }
if grep -E "not found|undefined symbol" <<< "$result"; then exit 1; fi'

load() {
  local output
  if output=$(docker run --rm -v "$driver:/driver.so:ro" "$1" bash -c "$check" 2>&1); then
    echo "$1: loads"
  else
    printf "%s\n::error::The driver doesn't load on %s\n" "$output" "$1"
    return 1
  fi
}

processes=()
for system in "${systems[@]}"; do
  load "$system" &
  processes+=($!)
done
failed=0
for process in "${processes[@]}"; do wait "$process" || failed=1; done
exit $failed
