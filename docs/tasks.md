# LaneLedger: задачі bare metal

Один main loop, без RTOS. C031C6, 48 MHz; вимір часу — SysTick VAL + HAL tick, unsigned subtraction. Дозволена довжина одного інтервалу us < 2^32 us; таймер ms має окремі wrap-тести на host.

| Задача | Період / подія | Вимога / межа | Дані та ресурси |
|---|---|---|---|
| ADC | 40 ms | цільова реакція зони ≤450 ms | PA0, поріг300–1200 mm |
| HC-SR04 | 70 ms A/B,140 ms одна зона | ECHO ≤30 ms | PA6/7,PB0/10; median3,hysteresis80 mm |
| BMP180 start/read | 1000 ms, окреме read ≥6 ms | fallback20.0°C при fault | GPIO I2C PB8/9, збережений драйвер ЛР2 |
| Маршрут | після повної пари A/B; timeout у loop | 3000 ms; лише повний порядок | FR04–06, власна state machine |
| Запис | результат маршруту | append,CRC32,commit-last | 128×32 B, останні4KiB flash; full/error явні |
| UART RX | IRQ на байт | ring255 корисних байтів,ORE/drop counters | USART2,1152008N1; штамп newline в ISR |
| Команди | до1команди/обхід,64байти parsing budget | перший ACK ≤100 ms від newline | zones,threshold,status,export,reset-session |
| Log | 5000 ms та зміни стану | MCU timestamps | блокувальна TX, навантаження вимірюється |

SysTick збільшує HAL tick; USART2 IRQ зберігає байт і час кінця команди, без printf/HAL timeout. EXTI кнопки лишився зі стартового шаблону, у прикладній логіці не використовується. Стан зони і маршруту належить main. RX індекси aligned16bit, один producer/consumer, DMB; при переповненні parser відкидає пошкоджений рядок до newline. `volatile` забезпечує видимість, а не складну атомарну операцію.

Завершені події: pass_id,direction,a_enter_ms,b_enter_ms,transit_ms,completion_kind; valid bits 0=A,1=B,2=transit. Direction1=A→B,2=B→A,0=невизначено. Новий рух приймається лише після обох FREE; старт із зайнятої/unknown зони не вигадує вхід.

`export` повертає CRC-valid `RECORD` із flash та окремі `RECENT` із RAM; останні ніколи не є доказом збереження. `reset-session` обнуляє лише ab/ba; `erase-journal` явно дозволяється тільки при обох FREE. Автоматичного erase/перезапису старих записів немає.
