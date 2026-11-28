# LaneLedger — відтворювана базова лінія для ЛР4

Щолоков Ростислав Васильович, ІО-34. Це bare metal ЛР3, без реалізації FreeRTOS.

Виміряний source ac494d636571e35ce9b1716a2e1ebe8e66b4fd0b, ELF SHA256 61a24f8b0b987a73ee63605677b91102f4c4579be38cb18eda3b811ea0edd1a2. Дата дослідів 13.11.2026. Результати належать зазначеному ELF і не описують іншу збірку. Для порівняння ЛР4 виконати обидві версії в один день з однаковими входами й конкуренцією host.

Стенд Nucleo-C031C6,48MHz,UART1152008N1; pin map у docs/pinout.md і tasks.md. Середовище Ubuntu24.04,Docker,STM32 HAL1.0.1,Wokwi4.1.0. GPIO I²C PB8/PB9 лишається. Native flash Wokwi повернула damaged128/records0; відновлення записів у цій моделі не підтверджено. Host fake NOR/CRC — окремий рівень.

## Збірка та запуск

`make build`, `make test` у корені. Clean rebuild може змінити banner/ELF через FW_SOURCE=HEAD; контрольні ELF/HEX/map збережені у docs/evidence/lab3/frozen. Для відтворення виміряної конфігурації запускати саме frozen ELF. Генератор копіює firmware/build, тому після нового build явно підставити frozen ELF/HEX у створений stand і перевірити SHA.

`python3 tools/make-lab3-stand.py /absolute/own/stand --mode 0` створює S1; mode6 — S3, mode1 — S2. Буфер10млн змін, порт48462, свій capture.vcd. Code1.146.0/Wokwi4.1.0, Privacy=true; параметри процесу: --disable-renderer-backgrounding, --disable-backgrounding-occluded-windows, --disable-background-timer-throttling. Паралельно працювали дві ізольовані моделі; rootконфігурація ЛР2 використовує4464.

`python3 tools/collect-lab3.py /absolute/output --elf /absolute/stand/firmware.elf --target-ms 310000 --max-wall-seconds 1400` перед Start. S3 target750000, додається `--input-plan docs/evidence/lab3/S3-final/stand-inputs/input-plan.json`; у diagram fixture:TX від'єднано від PA3 і `$serialMonitor:TX` під'єднано. S1/S2 використовують fixture UART. S2 target3600000, maxwall14400; автоматичний collector формує S2.result.json. Target завершується із запасом2000ms MCU. Stop після результату експортує nativeVCD; тільки тоді копіювати та аналізувати.

`python3 tools/analyze-lab3.py /absolute/output --plot` (matplotlib потрібний лише для графіка). В output мають бути capture.vcd,stand.json,S2.result.json. D0TX,D1RX,D2TRIGA,D3ECHOA,D4TRIGB,D5ECHOB,D6PA4,D7PA10,1ns event quantization. Та сама методика SysTick-us, stat/period/drop/ORE/heap/stack і VCD pairing має зберегтися у RTOS. Частота/host receive не є MCU latency. Крокова debugger-пауза не допускається у вимірюванні.

## Точні сценарії

- S1 mode0,>=310000ms: далекі зони, ADC2048, BMP24°C, лише діагностика; тисячі релізів.
- S3 mode6,>=750000ms: 0–2s A echo absent/SDA low,10–250s60штатних маршрутів по4s (30each);250–280sambiguous/return/threshold/SDA;280–420s35маршрутів під export;420–440sstatus5/20/100/1000Hz;445sreset-session/status/export;450–750s30timeout+30echo зі зміною ADC після входу. Input-plan збережений, фактичні передачі transmitted.jsonl; не підміняти його лише fixture C schedule.
- S2 mode1,>=3600000ms MCU: один повний маршрут на хвилину від10s, напрямок чергується, status на30s кожної хвилини, stats на5/3598s; потрібні30each,BOOT1,жодного reset/discontinuity,свіжі кінцеві stats,heapстабільний.
- Відмови/startup: S3 перші2s і271–275s, відновлення BMP/A; host fakebus NACK/ID/timeout. Reset лічильників після flood і наступні команди підтверджені raw.
- Power loss: `make test` виконує journal30IDs/reopen/33bytecuts/256bitcorruptions/full128/duplicate, образ firmware/build/host/journal-30.bin. У hostмоделі30records перевірено після reset і cut31st; ECC не моделюється.

## Метрики і гіпотези

Фінальні повні stats/periods/memory/results — у docs/evidence/lab3/{S1-final,S3-final,S2-final}/S2.result.json. Каталог S2 містить результат завершеного безперервного запуску. Мін/avg/max часу ADC,ping,BMP,route,store,command,log,loop,reply; фактичні періоди/джитер/missed; реакція zoneVCD; повний перший рядокUART; RXdrop/ORE/TXfaults; stackpaint2048,heapдоinit/післяinit/кінець; FLASH/RAM/map/su. Store42–53us у Wokwi — невдала спроба, не час flash-write.

S1/S3: pingmax173156/836329us; ADCmiss3/737; pingmiss1/345; zoneS3max823.197ms; нормальні30+30,export26/35;ACKstartmax2.009433s;RXdrop39228;stack880/936B;heap1032B. [Реєстр](limitations.md) містить L1reaction≤450ms/35of35,L2miss−90%,L3ACK≤100msпри20Hzале1000Hzнеобіцяється,L4faultдодаток≤20ms,L5RAM+≥1KiB/startбеззначноговиграшу. Кожну гіпотезу перевірити однаковим методом; невиграш ОС є допустимим результатом.


Фінальний S2: **3602026ms MCU**, UTC2026-11-13T15:11:00.074618Z–16:11:09.649521Z, BOOT1/maxgap1003ms,30AB+30BA,heap1032→1032B,stack896/2048B,active16.4%,RXdrop/ORE/TXfaults0. Перший повний ACKmax133.383ms (FR07failedнавітьnominalпісляstats). Секундний/70msперіоди лишилися фактично виміряними, нульовийджитерне заявлений. [S2](evidence/lab3/S2-final/S2.result.json).


## Фінальна таблиця тієї самої прошивки

| Метрика | S1 | S2 | S3 |
|---|---:|---:|---:|
| MCU інтервал, мс | 312972 | 3602026 | 752589 |
| Ping max, мкс | 173156 | 173156 | 836329 |
| Ping missed | 1 | 1 | 345 |
| ADC max, мкс | 133958 | 133958 | 792937 |
| ADC missed | 3 | 3 | 737 |
| BMP max, мкс | 1017990 | 1017990 | 1710630 |
| Loop max, мкс | 106475 | 106475 | 757540 |
| Стек, Б | 880 | 896 | 936 |
| Heap, Б | 1032 | 1032 | 1032 |
| Активна частка, ‰ | 165 | 164 | 272 |
| RX drop, байт | 0 | 0 | 39228 |
| ORE | 0 | 0 | 0 |

Частка активних задач кумулятивна, а не енергоспоживання. Stats до кінцявиводу не включає поточний ACK; повні дротові перші рядки S1/S2 до130.802/133.383ms, S3усіACKstartдо2009.433ms. Вимога100msпорушена. Для повторенняважливіraw/standinputs, а не лише ця таблиця.

Початок нових RXвтрат у sweep між20і100команд/с:drop3325не змінювавсяна5/20Hz,на434999ms(100Hz)4988,на439987ms(1000Hz)38852. Ця межа стосується RXвтрат;100msACKвже порушувавсяпісляstats/exportпринизькійчастоті.
