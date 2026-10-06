# Компоненти DrawerLog

## Первинні джерела

- [ST DS13867 rev.4, STM32C031x4/x6](https://www.st.com/resource/en/datasheet/stm32c031c6.pdf), с.28..38, табл.12,13,15. Це Cortex-M0+, 48 МГц, 32 КБ Flash, 12 КБ RAM. Приклад Cortex-M4 з методички сюди не переноситься.
- [ST RM0490](https://www.st.com/resource/en/reference_manual/rm0490-stm32c0x1-advanced-armbased-32bit-mcus-stmicroelectronics.pdf), розділи RCC, ADC, I2C та USART. TIMINGR задає тривалості фаз I²C; ADC бере 12 МГц після дільника 4 від PCLK 48 МГц.
- [ST UM2953 rev.2](https://www.st.com/resource/en/user_manual/um2953-stm32-nucleo64-board-mb1717-stmicroelectronics.pdf), §6.5 живлення, §6.9 VCP, §7 і таблиці роз'ємів. Це MB1717, а не MB1136 з іншої серії Nucleo.
- [TDK/InvenSense MPU-6000/6050 Product specification rev.3.4](https://invensense.tdk.com/wp-content/uploads/2015/02/MPU-6000-Datasheet1.pdf), §6.1..6.4 електричні параметри, §9.3 I²C, §9.1 pinout.
- [TDK/InvenSense Register map rev.4.2](https://invensense.tdk.com/wp-content/uploads/2015/02/MPU-6000-Register-Map1.pdf), §4.4..4.6 конфігурація, §4.17..4.19 дані, §4.28 живлення, §4.32 ідентифікатор.
- [Wokwi MPU6050](https://docs.wokwi.com/parts/wokwi-mpu6050), [LDR](https://docs.wokwi.com/parts/wokwi-photoresistor-sensor), [контакт](https://docs.wokwi.com/parts/wokwi-pushbutton), [Nucleo](https://docs.wokwi.com/parts/board-st-nucleo-c031c6). Документація моделі є первинним джерелом саме для віртуального компонента.
- [Wokwi logic analyzer](https://docs.wokwi.com/parts/wokwi-logic-analyzer), [імпорт у PulseView](https://docs.wokwi.com/guides/logic-analyzer).

## Електричні рішення

| Пристрій | Інтерфейс, підключення | Живлення і струм | Потрібні регістри / фізичний зміст |
|---|---|---|---|
| MPU6050 | I²C PB8 SCL / PB9 SDA, 7-bit 0x68 при AD0=GND, Standard mode | Кристал VDD 2.375..3.46 В, 3.9 мА типовий accel+gyro. 3V3, спільна GND. Резистори SCL/SDA 4.7 кОм до 3V3 | 0x75 WHO_AM_I=0x68; 0x6B=0x01 wake/PLL; 0x1A=3 DLPF; 0x19=9 дільник 100 Гц; 0x1B=0 ±250°/с; 0x1C=0 ±2g. Burst 0x3B..0x48, big-endian signed, 16384 LSB/g, 131 LSB/(°/с), T=raw/340+36.53 |
| LDR-модуль | AO до PA0 ADC_IN0; DO не використовується | VCC=3V3, AO у межах 0..3V3. Серія LDR+10 кОм, струм подільника ≤0.33 мА. Струм компаратора/LED моделі не визначено | Реєстрів/ID немає. Низький ADC означає яскраве світло. gamma=0.7, rl10=50 кОм є параметрами моделі, не калібруванням реального GM5528 |
| Контакт | PA1 input pull-up, замикання до GND | 3V3 логіка, близько 0.08 мА за орієнтовного pull-up 40 кОм | ID немає. Натиснуто=LOW=відкрито. Розімкнуто=HIGH=закрито. Антидребезг програмний |
| LED LD4 | PA5 GPIO output | Бортова обв'язка MB1717 | ЛР1 heartbeat; ЛР2 стан OPEN або несправність датчика |
| UART | PA2 TX / PA3 RX AF1 USART2 | 3.3 В TTL, 115200 8N1 | Built-in serial monitor Wokwi; у фізичній платі VCP за UM2953 §6.9 |

Точний фізичний LDR-модуль не обрано, тому невідомий його паспортний піковий струм. Для реального стенда резервується 10 мА на цей модуль, 5 мА на MPU, до 1.5 мА на pull-up та контакт. Разом периферійний резерв 20 мА; це проєктна оцінка, не вимірювання. У UM2953 §6.5.2 вихід 3V3 обмежений 500 мА за умови живлення і теплового бюджету всієї плати. Перед фізичним монтажем слід перевірити конкретний breakout, струм MCU/ST-Link і запас регулятора. Wokwi споживання, просідання живлення й фронти RC не вимірює.

Готовий 5-вольтовий LDR-модуль не можна без перевірки приєднувати AO до ADC. Навіть якщо цифровий GPIO допускає 5 В, аналогове вимірювання обмежене VDDA. Камера, SPI flash і PWM не потрібні для цієї функції та у формі B не додаються.

У ЛР2 апаратний I2C1 після стартового init вимикається. Протокол на тих самих PB8/PB9 реалізує кооперативний автомат HAL GPIO; виміряна медіанна частота SCL близько 3.55 кГц. Причини переходу і runtime-перевизначення AF6 наведено в pinout.md, первинні записи — у captures/. ЛР1 за тегом lab1 використовує апаратний HAL probe.
