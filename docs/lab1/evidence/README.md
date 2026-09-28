# Перевірка ЛР1

Реальні запуски 16.10.2026 UTC. Дві чисті збірки: clean-build-1.log, clean-build-2.log та reproducibility.json. ЛР1 ELF/HEX/BIN збережено поруч.

Wokwi VS Code 4.0.0: uart-i2c-probe.vcd, часовий крок 1 нс, trigger off, SCL=PB8, SDA=PB9, TX=PA2, LED=PA5. Початок запису від reset, тривалість 27.37 с. Первинний UART отримано декодуванням TX, а не з host-моделі.

Відтворення: checkout lab1, make build, F1 → Wokwi: Start Simulator. Після 3 ticks натиснути Stop, зберігається wokwi.vcd. Декодування: sigrok-cli -I vcd:downsample=50 -i uart-i2c-probe.vcd -P i2c:scl=SCL:sda=SDA. Для UART: -P uart:tx=TX:baudrate=115200 -A uart=tx-data. Частота імпорту 20 МГц; значення декодера 68 є 7-бітною адресою 0x68.

Побачено START, wire byte D0, ACK, STOP. ADC у ЛР1 лише ініціалізований. Фізична плата, електричні фронти та віддалений CI не перевірялися.
