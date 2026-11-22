#include "stm32f10x.h"

/* DWT 周期计数器寄存器地址。
 * 旧版 core_cm3.h 里没有 DWT 定义，所以手动定义这两个寄存器 */
#define DWT_CTRL    (*(volatile uint32_t *)0xE0001000UL)   /* DWT 控制寄存器 */
#define DWT_CYCCNT  (*(volatile uint32_t *)0xE0001004UL)   /* DWT 周期计数寄存器 */

/**
  * @brief  初始化 DWT 周期计数器，用于微秒延时
  * @note   必须在 main 最开始调用一次。
  *         为什么不用 SysTick：FreeRTOS 用 SysTick 产生 1ms 节拍，
  *         原来的 Delay_us 会改写 SysTick 把它搞坏，导致任务睡不醒。
  *         改成 DWT 后两者互不干扰。
  */
void Delay_Init(void)
{
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;   /* 打开跟踪使能 */
	DWT_CYCCNT = 0;
	DWT_CTRL  |= 1;                                   /* 使能周期计数器 */
}

/**
  * @brief  微秒级延时（基于 DWT 周期计数器）
  * @param  xus 延时微秒数
  * @note   72MHz 下 1us = 72 个周期。用无符号减法，计数器溢出也能正确工作
  */
void Delay_us(uint32_t xus)
{
	uint32_t start = DWT_CYCCNT;
	uint32_t ticks = xus * 72;          /* 72MHz 下每微秒 72 个周期 */

	while((DWT_CYCCNT - start) < ticks)
	{
	}
}

/**
  * @brief  毫秒级延时
  */
void Delay_ms(uint32_t xms)
{
	while(xms--)
	{
		Delay_us(1000);
	}
}

/**
  * @brief  秒级延时
  */
void Delay_s(uint32_t xs)
{
	while(xs--)
	{
		Delay_ms(1000);
	}
}
