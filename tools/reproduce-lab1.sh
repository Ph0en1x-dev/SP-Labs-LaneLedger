#!/bin/sh
set -eu
dest=docs/evidence/lab1
mkdir -p "$dest"
docker --version
for run in 1 2; do
    make clean
    make build > "$dest/build-$run.log" 2>&1 || { tail -20 "$dest/build-$run.log"; exit 1; }
    shasum -a 256 firmware/build/firmware.elf firmware/build/firmware.hex firmware/build/firmware.bin > "$dest/build-$run.sha256"
    printf 'Clean build %s\n' "$run"
    tail -5 "$dest/build-$run.log"
done
diff -u "$dest/build-1.sha256" "$dest/build-2.sha256"
cat "$dest/build-2.sha256"
printf 'ELF/HEX/BIN: identical SHA-256 across both clean builds\n'
