# Архітектура та перевірка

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

Host-тести використовують assert.h. Fake повертає дані, а recorded-call assertions перевіряють точну послідовність регістрів і значень, тобто виконують роль mock. Недолік assert.h: перша невдача зупиняє процес, немає XML-звіту чи незалежного запуску окремих assertions. Vendor/Core/Platform не входять до coverage: вони залежать від MCU-регістрів, interrupts і моделі часу. Їхню інтеграцію перевіряє Wokwi/VCD; фізична електрика та stress UART не перевірені. Пороги CI: ≥95% рядків і ≥90% гілок App/Devices. Пороги не доводять коректність симулятора чи адаптера GPIO.

`.github/workflows/ci.yml` налаштовано на build/test/coverage. Це конфігурація. Віддалений workflow не запускався.
