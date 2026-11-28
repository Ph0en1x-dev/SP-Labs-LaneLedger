# LaneLedger

Щолоков Ростислав Васильович, ІО-34. Реєстратор повного проходу двох HC-SR04 зон. Ubuntu24.04, Docker, STM32 HAL, Wokwi, Nucleo-C031C6.

ЛР3 збережена окремим build target. ЛР4 використовує FreeRTOS V11.1.0, задачі zones/bmp/io і чергу повідомлень. Прикладна логіка розпізнає порядок A→AB→B→EMPTY і дзеркальний, відрізняє ambiguous, return, echo та timeout. BMP180, поріг ADC із фіксацією, UART і CRC-журнал працюють через наявні драйвери. Результати й межі перевірки наведено у [ЛР4](docs/lab4-report.md).

```sh
make build                    # FreeRTOS, 1000 Hz
make build LAB=3 FW_SOURCE=ac494d636571
make build LAB=4 TICK_HZ=100    # alternate S3
make test
```

Команди: `zones`, `threshold`, `status`, `stats`, `export`, `reset-session`, `erase-journal`. Export розрізняє persistent RECORD та volatile RECENT. Reset-session змінює тільки сеансові лічильники. У Wokwi native flash environment-limited; host CRC/power-cut тести пройшли, RAM не видається за persistence.

[Результати ЛР3](docs/lab3-report.md) · [Задачі](docs/tasks.md) · [Реєстр обмежень](docs/limitations.md) · [База ЛР4 / відтворення](docs/baseline-lab4.md) · [PRD](docs/PRD.md) · [Піни](docs/pinout.md) · [Архітектура](docs/architecture.md) · [PDF](docs/reports/).

Фінальний образ ЛР3 та його SHA-256 збережено в `docs/evidence/lab3/frozen`. Нинішній `wokwi.toml` запускає FreeRTOS 1000 Гц. Вимірювальні сценарії використовують окремі конфігурації стендів і захоплення VCD. Перед зіставленням із попередніми результатами звіряйте SHA-256 нового ELF і HEX із виміряним образом.
