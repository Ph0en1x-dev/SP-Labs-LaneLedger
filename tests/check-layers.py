#!/usr/bin/env python3
import pathlib
import re

root = pathlib.Path("firmware")
allow = {
    "App": {"zones.h", "passage.h", "journal.h", "stdbool.h", "stdint.h", "stddef.h"},
    "Devices": {"lane_sensors.h", "stdbool.h", "stddef.h", "stdint.h"},
    "Platform": {"lane_text.h", "lane_board.h", "lane_sensors.h", "zones.h", "main.h", "stdio.h", "string.h", "passage.h", "journal.h", "lane_flash.h", "lane_perf.h", "malloc.h", "stdint.h", "lane_os.h", "FreeRTOS.h", "task.h", "queue.h", "semphr.h"},
}
for layer, includes in allow.items():
    for source in sorted((root / layer).iterdir()):
        if source.suffix not in {".c", ".h"}:
            continue
        for header in re.findall(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', source.read_text(), re.M):
            if header not in includes:
                raise SystemExit(f"{source}: disallowed dependency {header}")
print("Layer dependencies: PASS")
