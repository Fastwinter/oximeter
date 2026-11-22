#ifndef __MAX30102_H
#define __MAX30102_H

#include "stm32f10x.h"

extern float PP_Value;
extern uint16_t HB_Count;
extern uint8_t HeartRate;
extern float    Ir_DC;         //红外直流（血氧要用）
extern float    Red_PP;        //红光峰峰值
extern float    Ratio_R;       //比值 R（调试用）
extern float    SPO2;          //血氧 

/*地址宏*/
#define MAX30102_ADDR_W        0xAE
#define MAX30102_ADDR_R        0xAF
#define MAX30102_PART_ID       0xFF
#define MAX30102_MODE_CONFIG   0x09    //芯片模式配置
#define MAX30102_W_PTR         0x04    //FIFO写指针，芯片写到哪
#define MAX30102_OVER_COUNTER  0x05    //FIFO溢出计数
#define MAX30102_R_PTR         0x06    //FIFO读指针，我读到哪
#define MAX30102_FIFO_CONFIG   0x08    //配置FIFO的模式
#define MAX30102_FIFO_DATA     0x07    //FIFO存放数据点
#define MAX30102_SPO2_CONFIG   0x0A    //配置SPO2模式
#define MAX30102_LED_RED       0x0C    //红光LED电流
#define MAX30102_LED_IR        0x0D    //红外LED电流

/*配置宏*/
#define MAX30102_MODE_RESET       0x40   //重置芯片设置
#define MAX30102_FIFO_CONFIG_VAL  0x1F   //不平均 + 允许覆盖 -> 输出100sps
#define MAX30102_SPO2_CONFIG_VAL  0x47   //8192nA / 100sps / 411us(18bit)
#define MAX30102_RED_LED_VAL      0x25   //LED电流 7.4mA（0.2mA/档），再往上调容易饱和
#define MAX30102_IR_LED_VAL       0x13   //LED电流 3.8mA（0.2mA/档），再往上调容易饱和
#define MAX30102_MODE_SPO2        0x03   //SpO2模式：红光+红外交替
#define Pulse_WindowNum           128
#define Ir_PP_Thr_Min             30     //峰峰值小于它认为没手指
#define HB_Refractory             32     //心跳不应期：32 样本 = 320ms -> 上限 187bpm
#define RR_Average_Num            4      //最近 4 个间隔求平均
#define HB_FS                     100    //采样率，FIFO_CONFIG=0x1F -> 100sps

uint8_t MAX30102_Write(uint8_t Address, uint8_t Data);
uint8_t MAX30102_Read(uint8_t Address, uint8_t *Data);   
uint8_t MAX30102_Read_ID(void);
uint8_t MAX30102_Init(void);
uint8_t MAX30102_FIFO_Sample(void);
uint8_t MAX30102_Read_FIFO(uint32_t *Red_Data,uint32_t *Ir_Data);
uint8_t MAX30102_HeartRate(uint32_t Ir);
uint8_t MAX30102_SPO2(uint32_t Red);
                             

#endif
