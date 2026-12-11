#ifndef VITALS_H
#define VITALS_H

#include "stm32f10x.h"
#include "MAX30102.h"

/* 报警位掩码，可以同时置位 */
#define VITAL_ALARM_TEMP    0x01u
#define VITAL_ALARM_SPO2    0x02u
#define VITAL_ALARM_HR      0x04u

/*
 * 各任务之间共享的一份“生命体征快照”。
 * 采样任务写心率/血氧，温度任务写体温，显示/蓝牙/报警任务读。
 * 所有读写都在临界区里完成，读到的永远是一致的一份数据，
 * 不会出现“心率是新的、血氧还是旧的”这种半更新状态。
 */
typedef struct
{
    int16_t  TempX10;      /* 体温，单位 0.1°C */
    uint16_t Beats;        /* 累计心跳数 */
    uint8_t  HR;           /* bpm */
    uint8_t  SpO2;         /* % */
    uint8_t  Finger;       /* 1 = 手指在位 */
    uint8_t  Measuring;    /* 1 = 手指在位但仍在积累/信号不足 */
    uint8_t  TempValid;
    uint8_t  HRValid;
    uint8_t  SpO2Valid;
    uint8_t  MaxOk;        /* MAX30102 在线 */
    uint8_t  DsOk;         /* DS18B20 在线 */
    uint8_t  Alarm;        /* VITAL_ALARM_* 位掩码 */
} Vitals_t;

void Vitals_Init(void);
void Vitals_Get(Vitals_t *Out);

void Vitals_SetMax(const MAX30102_Vitals_t *In);   /* 传感器在线且本次有数据 */
void Vitals_SetMaxLost(void);                      /* 传感器掉线，清空心率/血氧 */
void Vitals_SetMaxOk(uint8_t Ok);                  /* 只更新在线标志（开机用） */
void Vitals_SetTemp(int16_t TempX10, uint8_t Valid, uint8_t DsOk);
void Vitals_SetAlarm(uint8_t Alarm);

#endif
