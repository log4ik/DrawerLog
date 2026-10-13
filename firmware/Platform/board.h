#ifndef DRAWERLOG_BOARD_H
#define DRAWERLOG_BOARD_H
#include "main.h"
extern ADC_HandleTypeDef hadc1;
extern I2C_HandleTypeDef hi2c1;
extern UART_HandleTypeDef huart2;
#define CONTACT_PORT GPIOA
#define CONTACT_PIN GPIO_PIN_1
#define ADC_MARKER_PORT GPIOB
#define ADC_MARKER_PIN GPIO_PIN_0
void board_start(void);
void board_step(void);
#endif
