# LaneLedger

Щолоков Ростислав Васильович, ІО-34. Макет для реєстрації напрямку та часу проходження двох зон.

ЛР1: bring-up Nucleo-C031C6, HAL, USART2 115200 8N1, PA5 та пробний запит I²C без підключеного BMP180. Середовище: Ubuntu 24.04, Docker, STM32 HAL, Wokwi.

```sh
make build
./tools/reproduce-lab1.sh
```

У VS Code відкрийте цей каталог і виконайте **Wokwi: Start Simulator**. Побачите повідомлення запуску та `tick` щосекунди. Див. [вимоги](docs/PRD.md), [компоненти](docs/hardware-components.md), [план](docs/lab-plan.md) і [походження коду](docs/starter-template.md).

[Звіт ЛР1](docs/reports/Лабораторна_робота_1_Ростислав_Щолоков_ІО-34.pdf) · [Виміряні ELF та HEX](docs/evidence/lab1/measured/)
