#include "stm32f10x.h"
#include "Delay.h"
#include "DS18B20.h"
#include "FreeRTOS.h"
#include "task.h"

/*
 * DS18B20 单总线时序是微秒级的，必须防止被中断拉长：
 *   - 复位脉冲里的 480us 低电平被拉长到 960us 以内还能接受，
 *     但存在脉冲的采样窗口只有 15~60us，所以整段复位放进临界区；
 *   - 读写时隙的采样点也在 15us 附近，因此每个位用一个临界区，
 *     而不是整帧都关中断，避免 1ms 的 SysTick 被耽误太久。
 *
 * 本驱动把 PA3 一直配置成开漏输出：写 1 即释放总线，
 * STM32 的开漏输出模式下 IDR 仍能读到引脚真实电平，所以省掉了
 * 每个位都切换输入/输出方向的 GPIO_Init 调用。
 */

#define DS18B20_W(x)   GPIO_WriteBit(GPIOA, GPIO_Pin_3, (BitAction)(x))
#define DS18B20_R()    GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_3)

void DS18B20_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;

	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_OD;
	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_3;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	DS18B20_W(1);   /* 释放总线，靠外部上拉保持高电平 */
}

uint8_t DS18B20_Reset(void)
{
	uint8_t Ack;

	taskENTER_CRITICAL();

	DS18B20_W(0);
	Delay_us(480);
	DS18B20_W(1);          /* 释放总线 */
	Delay_us(60);          /* 15~60us 后器件拉低表示存在 */
	Ack = (uint8_t)DS18B20_R();
	Delay_us(420);         /* 等存在脉冲结束 */

	taskEXIT_CRITICAL();

	return Ack;            /* 0 = 有器件应答 */
}

static void DS18B20_WriteBit(uint8_t Bit)
{
	taskENTER_CRITICAL();

	DS18B20_W(0);
	if (Bit)
	{
		Delay_us(10);
		DS18B20_W(1);
		Delay_us(50);
	}
	else
	{
		Delay_us(60);
		DS18B20_W(1);
		Delay_us(10);
	}

	taskEXIT_CRITICAL();
}

static uint8_t DS18B20_ReadBit(void)
{
	uint8_t Bit;

	taskENTER_CRITICAL();

	DS18B20_W(0);
	Delay_us(3);
	DS18B20_W(1);          /* 释放总线，由器件决定电平 */
	Delay_us(10);
	Bit = (uint8_t)DS18B20_R();
	Delay_us(50);

	taskEXIT_CRITICAL();

	return Bit;
}

static void DS18B20_WriteByte(uint8_t Byte)
{
	uint8_t i;

	for (i = 0; i < 8; i++)
	{
		DS18B20_WriteBit((uint8_t)((Byte >> i) & 0x01u));
	}
}

static uint8_t DS18B20_ReadByte(void)
{
	uint8_t i, Byte = 0;

	for (i = 0; i < 8; i++)
	{
		if (DS18B20_ReadBit())
		{
			Byte |= (uint8_t)(0x01u << i);
		}
	}
	return Byte;
}

/* Dallas/Maxim 1-Wire CRC8（多项式 x^8+x^5+x^4+1，反射形式 0x8C）
 * 注意：变量不能叫 CRC，stm32f10x.h 里 CRC 是外设基地址宏。 */
static uint8_t DS18B20_CRC8(const uint8_t *Data, uint8_t Length)
{
	uint8_t Crc = 0;
	uint8_t i, j, Mix, Byte;

	for (i = 0; i < Length; i++)
	{
		Byte = Data[i];
		for (j = 0; j < 8; j++)
		{
			Mix = (uint8_t)((Crc ^ Byte) & 0x01u);
			Crc >>= 1;
			if (Mix) { Crc ^= 0x8Cu; }
			Byte >>= 1;
		}
	}
	return Crc;
}

uint8_t DS18B20_TempConvert(void)
{
	if (DS18B20_Reset() != 0) { return 0; }

	DS18B20_WriteByte(0xCC);   /* 跳过 ROM：总线上只有一个器件 */
	DS18B20_WriteByte(0x44);   /* 启动温度转换 */
	return 1;
}

uint8_t DS18B20_ReadTemp(int16_t *TempX10)
{
	uint8_t Scratchpad[9];
	uint8_t i;
	int16_t Raw;
	int32_t Value;

	if (TempX10 == 0) { return 0; }

	if (DS18B20_Reset() != 0) { return 0; }

	DS18B20_WriteByte(0xCC);   /* 跳过 ROM */
	DS18B20_WriteByte(0xBE);   /* 读暂存器，共 9 字节 */

	for (i = 0; i < 9; i++)
	{
		Scratchpad[i] = DS18B20_ReadByte();
	}

	/* 第 9 字节是前 8 字节的 CRC，校验失败就丢弃，避免把干扰值当体温 */
	if (DS18B20_CRC8(Scratchpad, 8) != Scratchpad[8]) { return 0; }

	Raw = (int16_t)(((uint16_t)Scratchpad[1] << 8) | Scratchpad[0]);

	/* DS18B20 量程 -55~+125°C，超出说明数据不可信 */
	if (Raw < -880 || Raw > 2000) { return 0; }

	/* 原始值分辨率 1/16°C，转换成 0.1°C 并四舍五入 */
	Value = (int32_t)Raw * 10;
	if (Value >= 0) { Value = (Value + 8) / 16; }
	else            { Value = (Value - 8) / 16; }

	*TempX10 = (int16_t)Value;
	return 1;
}
