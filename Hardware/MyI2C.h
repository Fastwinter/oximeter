#ifndef __MYI2C_H
#define __MYI2C_H

#include "stm32f10x.h"

void MyI2C_Init(void);
void MyI2C_Start(void);
void MyI2C_Stop(void);
void MyI2C_SendByte(uint8_t Byte);
uint8_t MyI2C_ReceiveByte(void);
void MyI2C_SendAck(uint8_t AckBit);
uint8_t MyI2C_ReceiveAck(void);

/* 总线恢复：从机把 SDA 拉死时，补 9 个时钟再加一个 Stop，让总线回到空闲 */
void MyI2C_Recover(void);

#endif
