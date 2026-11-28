# DrawerLog

Журнал доступу до шухляди.

Логовський Роман Ігорович, ІО-35.

Компоненти: MPU6050 I2C, LDR ADC, кнопка GPIO.

Середовище: Ubuntu 24.04, Docker, STM32 HAL, Wokwi. Платформа Nucleo-C031C6.

ЛР1, тег `lab1`: HAL bring-up, UART/LED, PRD та дві однакові чисті збірки.

ЛР2: контакт PA1 з debounce 40 мс, LDR PA0 ADC, MPU6050 I²C на PB8/PB9, незалежні події та RAM-журнал на 32 записи. У Wokwi використовується кооперативний I²C через HAL GPIO; I2C1 AF6 з ЛР1 деініціалізується на старті. [Обґрунтування](docs/pinout.md).

`make build` збирає прошивку. Схема `diagram.json`, налаштування Wokwi `wokwi.toml`.

Відкрити цю папку у VS Code, виконати `make build`, потім F1 → `Wokwi: Start Simulator`. `make flash` і `make monitor` збирають прошивку й нагадують команду запуску форми B. Фізична плата не використовується.

Перевірений запасний запуск ЛР2: новий Wokwi web проєкт Nucleo-C031C6, вміст локального `diagram.json`, F1 у редакторі → `Upload Firmware and Start Simulation` → `firmware/build/firmware.elf`. Після Stop повторний HAL-запуск потребує повторного Upload; звичайний Start може зібрати початковий Arduino sketch. SELFTEST та boot `DrawerLog lab2` підтверджують потрібну прошивку. Під час інтеграції webview VS Code іноді була порожньою; причину не встановлено.

`make test` запускає host-тести та перевіряє архітектуру й pinout. `make coverage` вимірює App/Devices. UART-команди: `p` WHO_AM_I, `n` навмисний NACK 0x69, `d` журнал, `h` довідка. Натиснута кнопка означає OPEN, світло є додатковим виміром. Пороги описано в PRD. Журнал втрачається при reset.

Документи: [PRD](docs/PRD.md), [компоненти](docs/hardware-components.md), [pinout](docs/pinout.md), [архітектура](docs/architecture.md), [захвати й аналіз](docs/captures/analysis.md), [ЛР1 PDF](docs/SP_lab01_Логовський_ІО-35.pdf), [ЛР2 PDF](docs/SP_lab02_Логовський_ІО-35.pdf). Результати перевірок зберігають фактичний час запусків. Віддалений CI не запускався; конфігурацію включено до репозиторію. Фізична плата не перевірялася.

[Звіт з лабораторної роботи 2](docs/SP_lab02_Логовський_ІО-35_чисті_кадри.pdf).
