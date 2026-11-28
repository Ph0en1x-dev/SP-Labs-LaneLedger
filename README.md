# LaneLedger

Щолоков Ростислав Васильович, ІО-34. Макет реєстратора проходження двох зон. Середовище: Ubuntu 24.04, Docker, STM32 HAL, Wokwi, Nucleo-C031C6.

На етапі ЛР2 одна прошивка читає обидва HC-SR04, BMP180 та потенціометр; обчислює зайнятість і фіксує поріг. Напрямок завершеного проходу і постійний журнал поза межами ЛР2.

```sh
make build
make test
make coverage
```

Відкрийте цей каталог у VS Code й запустіть **Wokwi: Start Simulator**. Перемикач біля A вимикає її ECHO, а команда `n` у UART відтворює NACK. Порт RFC2217: 4464. **Stop** зберігає новий `wokwi.vcd`; виміряна траса зберігається окремо.

[PRD](docs/PRD.md) · [Піни](docs/pinout.md) · [Архітектура](docs/architecture.md) · [Аналіз сигналів](docs/captures/analysis-lab2.md) · [PDF](docs/reports/).

[Звіт ЛР2](docs/reports/Лабораторна_робота_2_Ростислав_Щолоков_ІО-34.pdf) · [Виміряні ELF та HEX](docs/evidence/lab2/measured/)
