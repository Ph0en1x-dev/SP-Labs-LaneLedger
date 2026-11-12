# LaneLedger measurement fixture

Test equipment drives the original TRIG/ECHO, ADC, SDA and UART nets. Firmware is identical to the stock board build; no product function is invoked by the fixture. BMP180 remains the native component. Echo widths 3000/9000 us represent near/far; acoustics and physical power are outside this model.

API header source: https://github.com/wokwi/inverter-chip/blob/main/src/wokwi-api.h. API contract: https://docs.wokwi.com/chips-api/time, /gpio, /uart and /analog. SDK: local wasi-sdk clang. Build:

```sh
~/.wokwi/wasi-sdk/bin/clang -nostartfiles -Wl,--export-table -Wl,--no-entry -Wl,--export=chipInit -Wl,--allow-undefined -O2 -o tools/lab3-fixture/fixture.wasm tools/lab3-fixture/fixture.chip.c
python3 tools/make-lab3-stand.py /absolute/stand/path --mode 2
```

Mode0: idle; mode1: nominal one passage per60s, alternating direction; mode2: startup fault,30+30 passages in240s, ambiguous/return/mirror/timeout/echo/SDA,35 passages overlapping export, UART5/20/100/1000Hz sweep; mode3:4min nominal collector rehearsal. Full input timing is in fixture.chip.c. Export offsets use a fixed97ms progression for reproducibility.

The stand keeps RFC2217 48462, separate VCD and copied ELF/HEX with SHA256 in stand.json. Default root wokwi.toml retains4464. Native VCD channels: TX,RX,TRIGA,ECHOA,TRIGB,ECHOB,zone-change(PA4),export(PA10).

Collector (launch detached before Start) stops on a continuous interval of MCU timestamps, writes raw transport, UART, run identity and S2.result.json. Host wall time never establishes the target. A read timeout is not success. After completion Stop is still needed for native VCD writeback.

Mode4:30 cycles of10s, each with an occupied/locked threshold change and3000ms timeout, then ECHO loss/recovery while the threshold remains frozen. This isolates the missing timeout case: mode2's threshold-before-entry case is correctly not an occupied750mm zone. GPIO/firmware unchanged; separate input hash and capture required.
