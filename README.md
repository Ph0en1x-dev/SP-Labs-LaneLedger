# LaneLedger

Два ультразвукові канали визначають напрямок і тривалість проходу макета вантажу. Номінальна версія працює на Nucleo-C031C6 з QP/C 8.1.6 і FreeRTOS V11.1.0. Range зберігає фільтри, поріг і стан маршруту. Climate обслуговує BMP180. Ledger відповідає за UART, сеансові результати та читання Flash.

Після клонування виконайте `git submodule update --init firmware/Middlewares/qpc`. З кореня проєкту виконайте `make test-qp` для хостових тестів і `make build` для ARM-збірки в Docker. Основна конфігурація Wokwi відкриває ELF і HEX з `firmware/build-qp-t1000`. Таблиця підключень і вимоги знаходяться у `docs/pinout.md` і `docs/PRD.md`. Команди `zones`, `threshold`, `status`, `reset-session`, `export` і `erase-journal` приймаються через UART 115200 8N1. `stats`, `TASKS`, `STACK` та `QSTAT` виводять діагностику.

Джерела прошивки ЛР5 знаходяться у `firmware/LaneQP`, обробка кадрів і формат журналу у `firmware/App`. Варіанти EXPERIMENT призначені для окремих дослідів конкуренції, черг і пулу. Звичайна збірка використовує EXPERIMENT=0. Точна ревізія QP/C — `1a078e8ff21e36ab7c3a2b98a09e43712f18ec9e`. QP/C має подвійну ліцензію GPL-3.0-or-later або комерційну ліцензію Quantum Leaps. Умови розповсюдження бібліотеки наведено у `firmware/Middlewares/qpc/LICENSE.txt`. Дані FreeRTOS і його ліцензія збережені у `firmware/Middlewares/FreeRTOS`.

## Вимірювання та звіт

На годинному вході QP/C розпізнав усі 60 проходів. Усі 60 спроб запису у Flash завершилися помилкою. Час кожної версії та стан UART наведено у [порівнянні реалізацій](docs/comparison.md). [Звіт ЛР5](docs/reports/Лабораторна_робота_5_Ростислав_Щолоков_ІО-34.pdf).
