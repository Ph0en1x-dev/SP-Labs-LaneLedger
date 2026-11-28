# LaneLedger — компоненти прошивки

```mermaid
flowchart TD
    C["Core: CubeMX, startup, main"] --> B["Platform: Nucleo, HAL, планувальник опитування"]
    B --> D["Devices: BMP180, ECHO, ADC"]
    B --> A["App: медіана, зайнятість, фіксація порога"]
    B --> H["STM32 HAL / CMSIS"]
    D -. "LaneBus, read/write callback" .-> B
    T["Host tests"] --> D
    T --> A
```

Стрілка callback означає виклик реалізації, а не залежність заголовка від STM32. Driver і App збираються з бібліотекою C без HAL; правило перевіряє tests/check-layers.py. Platform має пін-карту, старт і адаптери. Core викликає `lane_run` із USER CODE; згенеровані блоки не містять прикладних правил. Makefile має окремі власні джерела; після повторної генерації CubeMX перевірити, що список не замінено.

Вендорний пакет: Cube FW_C0 1.0.1 у вихідному .ioc; STM32C0 HAL 1.0.1, ADC-файли з коміту 24999b605d0b9da3e4675c4c884036ae724bb59f; CMSIS зафіксовано vendoring у репозиторії. HAL: GPIO і EXTI для виводів/кнопки; RCC/PWR/FLASH/CORTEX для старту, тактів і SysTick; GPIO I²C для BMP180 (після тайм-аутів апаратного I2C1 в моделі); UART для журналу; ADC для PA0; HAL DMA як залежність компільованих модулів UART/ADC, без призначеного каналу і запуску передач DMA. Власний код компілюється з -Wall -Wextra.

70 мс між сусідніми запуском A/B, до 30 мс на одне ECHO; 40 мс номінально для ADC, 1000 мс для BMP180, 500 мс для зведення. Вимір температури запускається окремо від зчитування, з інтервалом щонайменше 6 мс. За відмови температура 20,0 °C маркується як fallback; за помилки ECHO зона невідома, фільтр набирає три нові вибірки. Блокування на ECHO та UART може відсунути інші вибірки; жорсткі дедлайни застосунку не заявлено.


## ЛР3: завершений маршрут і журнал

Platform/lane_board.c виконує ADC40ms,BMPstart/read1000ms,ping70ms,frameA/B,FSM,journal,однуUARTкоманду,status5000ms. App/passage.c приймає повний A/B кадр, окремо abort echo/timeout; unknown не означає EMPTY. App/journal.c —128×32B,CRC32,commit-last; Platform/lane_flash.c справді програмує doubleword HAL. RX IRQ з newline timestamp/ring255/drop/ORE; після HALTXtimeout відновлюються RXNEIE/EIE. Блокувальний TX лишається виміряним обмеженням.

`export` не приховує помилку носія: RECORD лише CRC-valid flash, RECENT лише RAM64. Reset-session не стирає журнал. Sourceac494d636571, frozenELF61a24f8…edd1a2. Повний [реєстр](limitations.md) і [базова лінія](baseline-lab4.md) відділяють підтверджені дефекти від L1–L5 та від межі Wokwi flash.
