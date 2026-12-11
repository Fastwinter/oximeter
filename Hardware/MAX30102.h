#ifndef __MAX30102_H
#define __MAX30102_H

#include "stm32f10x.h"

/*
 * MAX30102 血氧/心率传感器驱动。
 *
 * 数据通路：
 *   硬件 FIFO（32 点，100sps）
 *     -> MAX30102_FIFO_Available() 查待读点数
 *     -> MAX30102_FIFO_Read()      一次 I2C 事务突发读出 N 点
 *     -> MAX30102_Process()        逐点做直流跟踪、峰检测、血氧比值
 *
 * 这样采样任务每 50ms 取一次 FIFO，一次读 5 点左右，
 * 不会像逐点读那样每点两次 Start/Stop，也不会让 32 点 FIFO 溢出。
 */

/* 7 位地址 0x57，左移一位后：写 0xAE / 读 0xAF */
#define MAX30102_ADDR_W        0xAE
#define MAX30102_ADDR_R        0xAF

/*寄存器地址*/
#define MAX30102_REG_INTR_STATUS_1   0x00
#define MAX30102_REG_INTR_STATUS_2   0x01
#define MAX30102_REG_INTR_ENABLE_1   0x02
#define MAX30102_REG_INTR_ENABLE_2   0x03
#define MAX30102_REG_FIFO_WR_PTR     0x04   /* 芯片写到哪 */
#define MAX30102_REG_OVF_COUNTER     0x05   /* FIFO 溢出计数，读后清零 */
#define MAX30102_REG_FIFO_RD_PTR     0x06   /* 我读到哪 */
#define MAX30102_REG_FIFO_DATA       0x07
#define MAX30102_REG_FIFO_CONFIG     0x08
#define MAX30102_REG_MODE_CONFIG     0x09
#define MAX30102_REG_SPO2_CONFIG     0x0A
#define MAX30102_REG_LED_RED         0x0C
#define MAX30102_REG_LED_IR          0x0D
#define MAX30102_REG_PART_ID         0xFF

/*配置值*/
#define MAX30102_PART_ID_VALUE       0x15
#define MAX30102_MODE_RESET          0x40   /* 软复位 */
#define MAX30102_MODE_SPO2           0x03   /* 红光 + 红外 */
#define MAX30102_FIFO_CONFIG_VAL     0x1F   /* 不平均 + 允许覆盖 -> 100sps */
#define MAX30102_SPO2_CONFIG_VAL     0x47   /* 8192nA / 100sps / 411us(18bit) */
#define MAX30102_RED_LED_VAL         0x25   /* 红光 7.4mA（0.2mA/档） */
#define MAX30102_IR_LED_VAL          0x13   /* 红外 3.8mA（0.2mA/档） */

/* FIFO 深度，也是单次突发读取的最大样本数 */
#define MAX30102_FIFO_DEPTH          32
#define MAX30102_SAMPLE_RATE_HZ      100

/*-------- 算法参数，按实际佩戴情况可微调 --------*/
#define MAX30102_AC_WINDOW           128    /* 交流滑动窗口 128 点 = 1.28s */
#define MAX30102_BEAT_REFRACTORY     32     /* 不应期 320ms -> 心率上限 187bpm */
#define MAX30102_RR_AVG              4      /* 最近 4 个 RR 间隔求平均 */
#define MAX30102_FINGER_DC_MIN       5000.0f/* 原始值阈值：两路都大于它才认为有手指 */
#define MAX30102_IR_PP_MIN           30.0f  /* 红外交流峰峰值下限 */
#define MAX30102_RED_PP_MIN          10.0f  /* 红光交流峰峰值下限 */
#define MAX30102_DC_ALPHA            0.02f  /* 直流跟踪低通系数：截止约 0.3Hz，低心率不衰减 */
#define MAX30102_HR_MIN              30
#define MAX30102_HR_MAX              220
#define MAX30102_BEAT_TIMEOUT_S      8      /* 8s 没有新心跳就作废心率 */
#define MAX30102_RR_TOLERANCE_PCT    30     /* RR 偏离平均值超过 30% 判为伪峰 */
#define MAX30102_MAX_REJECTS         5      /* 连续剔除 5 个伪峰后重新开始测 */
#define MAX30102_SPO2_BAD_TIMEOUT_S  3      /* 3s 没有有效血氧就作废，避免显示旧值 */

/* 一次处理的结果 */
typedef struct
{
    uint8_t  hr;          /* 心率 bpm，0 表示无效 */
    uint8_t  spo2;        /* 血氧 %，0 表示无效 */
    uint8_t  finger;      /* 1 = 检测到手指 */
    uint8_t  hr_valid;
    uint8_t  spo2_valid;
    uint8_t  measuring;   /* 1 = 手指在位但还在积累/信号不足 */
    uint16_t beats;       /* 累计检测到的心跳数 */
} MAX30102_Vitals_t;

uint8_t MAX30102_Write(uint8_t Address, uint8_t Data);
uint8_t MAX30102_Read(uint8_t Address, uint8_t *Data);
uint8_t MAX30102_ReadID(void);
uint8_t MAX30102_Init(void);

int16_t MAX30102_FIFO_Available(void);
int16_t MAX30102_FIFO_Read(uint32_t *Red, uint32_t *Ir, uint8_t MaxSamples);

/* FIFO 发生过溢出（丢样本）时返回 1，读后自动清零 */
uint8_t MAX30102_TakeOverflow(void);

void MAX30102_AlgorithmReset(void);
void MAX30102_Process(uint32_t Red, uint32_t Ir, MAX30102_Vitals_t *Out);

#endif
