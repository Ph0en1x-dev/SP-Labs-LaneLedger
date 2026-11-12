#ifndef LANE_BOARD_H
#define LANE_BOARD_H
#include "main.h"
void lane_run(UART_HandleTypeDef *uart);
int lane_putchar(UART_HandleTypeDef *uart, int ch);
#endif
