# LaneLedger — результати ЛР3

Щолоков Ростислав Васильович, ІО-34. Один bare-metal super loop, C031C6. Виміряний ELF61a24f8…edd1a2/sourceac494d636571. [Підсумковий PDF](reports/Лабораторна_робота_3_Ростислав_Щолоков_ІО-34.pdf) містить реалізацію, методику та результати S1–S3.

FR-01/02/03/04/07 failed за фактичним S3, FR-05/06 verified, FR-08 environment-limited (host journal CRC/cut verified; nativeWokwi flash не зберігає records). Штатні30+30 проходів; під export26/35, реакція823.197ms проти450; ACKstart2.009433s проти100ms, RXdrop39228. Невдалі FR не перетворено на pass.

[Задачі](tasks.md) · [Обмеження](limitations.md) · [База ЛР4](baseline-lab4.md) · [Фінальний frozen ELF](evidence/lab3/frozen/FREEZE.json) · [S1](evidence/lab3/S1-final/S2.result.json) · [S3](evidence/lab3/S3-final/S2.result.json). У сирих UART/VCD, входах, manifest та SHA достатньо даних для перевірки цифр. Тривалість S2 визначено за часовими мітками MCU, а не за host elapsed.


Фінальний S2: **3602026ms MCU**, UTC2026-11-13T15:11:00.074618Z–16:11:09.649521Z, BOOT1/maxgap1003ms,30AB+30BA,heap1032→1032B,stack896/2048B,active16.4%,RXdrop/ORE/TXfaults0. Перший повний ACKmax133.383ms (FR07failedнавітьnominalпісляstats). Секундний/70msперіоди лишилися фактично виміряними, нульовийджитерне заявлений. [S2](evidence/lab3/S2-final/S2.result.json).
