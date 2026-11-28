# Архітектура та перевірка

Початкові розділи нижче описують ЛР2–ЛР3. Поточна організація ЛР4 наведена в останньому розділі та `rtos-design.md`; збережені попередні джерела збираються окремо.

`Core` задає HSI48, ADC, GPIO, USART2, IRQ. `Drivers` містить vendored ST HAL/CMSIS. `Platform/board.c` знає піни, HAL handles, TIM14 та UART-чергу. `Devices/mpu6050.c` знає регістри і контракт start/poll/cancel. `App/drawer.c` має debounce, гістерезис, події та кільцевий журнал.

```mermaid
flowchart TD
  Core[Core: init і IRQ] --> Platform[Platform: HAL адаптери і планування]
  Platform --> App[App: стан і журнал 32 записи]
  Platform --> Device[Devices: автомат MPU6050]
  Device --> Contract[Контракт start / poll / cancel]
  Platform --> HAL[ST HAL: GPIO ADC UART]
  Platform --> Timer[TIM14: мікросекунди]
  Tests[Host tests: mock bus і виміри] --> App
  Tests --> Device
```

Компонентна діаграма для друку також збережена в `lab2/img/components.svg`. App може включати лише власний заголовок, типи Device і стандартні C-заголовки. Device не включає HAL/Core/Platform. `tools/check_architecture.py` перевіряє whitelist include для всіх C/H цих двох каталогів, а `make test` запускає його перед тестами. Перевірка перевіряє також заголовок драйвера, тому заборона поширюється на непрямі залежності.

I²C обслуговується кооперативним автоматом на HAL GPIO. Немає HAL_Delay або циклу очікування прапорця. Швидкий сервіс шини працює кожну ітерацію; контакт, ADC і логіка виконуються раз за мілісекунду або за нового результату MPU. UART TX/RX працюють через interrupts, TX ring=1024 байти. Якщо черга заповнена, лічильник dropped збільшується, цикл сенсорів продовжується. `d` копіює 32 записи в окремий snapshot, потім видає їх поступово, щоб нові події не міняли dump під час передачі. RAM очищується при reset.

GPIO-контакт оновлюється незалежно від доступності MPU. Помилки каналів мають окремі прапори та валідність; stale IMU не проходить у детектор удару. Усі події одного кроку об'єднуються OR і створюють один запис. Події різних моментів утворюють різні записи.

HAL 1.0.1, CMSIS Core 5.3.0, CMSIS Device C0 1.0.0 включені файлами; SHA-256 inventory у `library-manifest.json`. Нові ADC-файли взято з ST v1.0.1. Код HAL не редагувався. Ввімкнені GPIO, ADC, UART, RCC, FLASH, PWR, CORTEX потрібні для периферії й HAL_Init; I2C зберігає конфігурацію та ранню діагностику, DMA потрібний як залежність HAL API, але каналів DMA немає. EXTI не використовується та вимкнений. RTOS і сторонніх бібліотек сенсорів немає.

Для власного коду ввімкнено -Wall -Wextra -Werror, -Os. При повторній генерації CubeMX важливо зберегти USER CODE виклики board_start/board_step та окремі каталоги Platform/Devices/App. Автоматичну повторну генерацію CubeMX не перевірено; .ioc і C звірено скриптом `check_pinout.py` та запуском.

Host-тести використовують assert.h. Fake повертає дані, а recorded-call assertions перевіряють точну послідовність регістрів і значень, тобто виконують роль mock. Недолік assert.h: перша невдача зупиняє процес, немає XML-звіту чи незалежного запуску окремих assertions. Vendor/Core/Platform не входять до coverage: вони залежать від MCU-регістрів, interrupts і моделі часу. Їхню інтеграцію перевіряє Wokwi/VCD. Пороги CI: ≥95% рядків і ≥90% гілок App/Devices. Пороги не доводять коректність симулятора чи адаптера GPIO.

`.github/workflows/ci.yml` налаштовано на build/test/coverage. Це конфігурація. Віддалений workflow не запускався.

## Розширення ЛР3

`App/archive` кодує записи й виконує scan/queue/commit через read/erase/program callbacks. `Platform/sd_archive` працює через SPI1 із зовнішньою microSD Wokwi: кожен зі 64 слотів займає окремий 512-байтний сектор, під час reclaim 32 сектори очищуються та перевіряються readback. `Platform/flash_archive` збережено для окремої перевірки внутрішньої flash, але не включено в цю збірку. Linker обмежує код 28 КиБ. Алгоритм архіву не залежить від HAL; host-тест моделює bitwise programming і розриви, але не часові характеристики MCU. Boot збережено в записі, щоб uptime різних запусків не виглядав єдиною часовою шкалою.

`Platform/measure` розширює TIM14 лише у foreground, акумулює статистику і виконує stack painting. `Core/sysmem` показує зсув heap break. Додано PB1 reaction/PB2 flash marker і кнопку fault, яка замикає SDA на землю. EXTI/DMA не додаються. Loop і STM32 HAL залишаються єдиною прошивкою без ОС. Точні обмеження таймера/CPU-метрики та неперевірені сценарії описано в `tasks.md` і `limitations.md`.


Синхронний reclaim 32 секторів блокує super loop: S3 виміряв затримки вище цілей. Час SD характеризує використану цифрову модель. TIM14 розширюється SysTick для охоплення кількох переповнень, поки переривання працюють.

## Поточна організація ЛР4

`RTOS/board_rtos.c` розподіляє роботу між contact, uart, imu й archive; правила App та драйвер Device залишаються незалежними від ОС. `RTOS/measure_rtos.c` використовує абсолютне HAL/TIM14 anchoring, TASK switch hooks та фарбування MSP. HAL1ms працює відTIM3, SysTick обслуговує FreeRTOS. Продукт має static allocation, heapOS0, TX512B та RXFIFO15B. Спільний I²C адаптер скидає незавершену транзакцію дев'ятьма SCL clocks+STOP; UART-статистика форматується між транзакціями. Довгі SD операції виконуються окремою низькопріоритетною задачею, їхня пропускна здатність і втрати вимірюються, а не припускаються.
