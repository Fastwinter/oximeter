#ifndef __HC05_H
#define __HC05_H

#include "stm32f10x.h"

void HC05_Init(void);
void HC05_SendByte(uint8_t Byte);
void HC05_SendString(const char *String);

/*
 * 把一帧生命体征发到蓝牙串口，格式（ASCII，9600 8N1）：
 *   T=36.5,HR=72,SPO2=98,F=1,AL=0\r\n
 * 所有数值字段始终是数字（无效时为 0），F=0 表示没有手指，
 * 这样上位机可以直接 atoi/sscanf 解析，不会因为 "--" 解析失败。
 * AL 是报警位掩码：bit0=高温，bit1=低血氧，bit2=心率异常。
 */
void HC05_Report(int16_t TempX10, uint8_t HR, uint8_t SpO2,
                 uint8_t Finger, uint8_t AlarmMask);

#endif
