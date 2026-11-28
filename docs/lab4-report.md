# DrawerLog, лабораторна робота 4

Логовський Роман Ігорович, ІО-35. FreeRTOS V11.1.0, GCC/ARM_CM0, Nucleo-C031C6, 48 МГц. Реалізація — у `firmware/RTOS`, ядро й ліцензія — у `firmware/Middlewares/FreeRTOS`. Початкова ЛР3 — `baseline/lab3/firmware`, похідна вимірювальна база — `baseline/lab3-clock-observed/firmware`. Правила App/Devices, пороги й SD-формат збережено. [Задачі](rtos-design.md), [порівняння](comparison.md).

`make test` перевіряє App/Devices, архів і валідатор. `make build` збирає RTOS1000Гц; `make build TICK_HZ=100 BUILD_DIR=build-rtos-100` —100Гц; `make build-lab3` — початкову ЛР3; `make build-lab3-observed` — порівнювану базу. Діагностичні BENCH-образи відділені від продукту.

25 листопада виміряно RTOS source `32476477e89577a5` та baseline `ca7274eff3f824a6`. Обидві реалізації завершують порожній dump. Baseline утримує відповідь p/n до прийняття наступної діагностики: 30 пар дали всі 60 відповідей. Обидві S1 завершили 325000 MCUms без подій; репетиції S2 — по245000 MCUms. Baseline повний S3 завершився, RTOS припинив усі MCU-маркери близько64,5с; причина не встановлена. Негативні S3/UART/fine-clock та попередня durable latency зберігають власні ELF і результати.

Обидва S2 виконані25листопада на заморожених ELF:3605003/3605000MCUms,один BOOT,без coarse-heartbeat gaps. Загальний результат обох failed через fine-clock; baseline також має неможливі STAT-тривалості, RTOS втратив3EVENT-рядки. Незалежний VCD підтвердив усі120реакцій з max231.056/41.052мс,SD — коректні sequence97–132. Ці підмножини не перетворюють загальний негативний S2 або невиконані часові FR на pass. Підсумковий PDF збережено у Lab04/Reports; джерела чисел і межі методів — у comparison.md та власному індексі доказів Lab04/Work.
