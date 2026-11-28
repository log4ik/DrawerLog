# DrawerLog

Журнал доступу до шухляди.

Логовський Роман Ігорович, ІО-35.

Компоненти: MPU6050 I2C, LDR ADC, кнопка GPIO.

Середовище: Ubuntu 24.04, Docker, STM32 HAL, Wokwi. Платформа Nucleo-C031C6.

ЛР1: HAL bring-up, UART 115200 8N1, LED PA5, перевірка присутності MPU6050 на I²C. Драйвери й прикладна логіка належать до ЛР2.

`make build` збирає прошивку. Схема `diagram.json`, налаштування Wokwi `wokwi.toml`.

Відкрити цю папку у VS Code, виконати `make build`, потім F1 → `Wokwi: Start Simulator`. `make flash` і `make monitor` збирають прошивку й нагадують команду запуску форми B. Фізична плата не використовується.

Документи: [PRD](docs/PRD.md), [компоненти](docs/hardware-components.md). Результати перевірок зберігають фактичний час запусків.

[Звіт з лабораторної роботи 1](docs/SP_lab01_Логовський_ІО-35.pdf).
