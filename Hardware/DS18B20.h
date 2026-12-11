#ifndef __DS18B20_H
#define __DS18B20_H

#include "stm32f10x.h"

void DS18B20_Init(void);

/* 复位并检测存在脉冲：返回 0 表示器件应答（和原工程语义一致），1 表示无应答 */
uint8_t DS18B20_Reset(void);

/* 启动一次温度转换：返回 1 成功启动，0 未检测到器件 */
uint8_t DS18B20_TempConvert(void);

/* 读取温度，单位 0.1°C（例如 365 表示 36.5°C）。
 * 内部会校验 1-Wire CRC；返回 1 表示数据有效，0 表示无器件/CRC 错/超范围。 */
uint8_t DS18B20_ReadTemp(int16_t *TempX10);

#endif
