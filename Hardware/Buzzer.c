#include "stm32f10x.h"
#include "Buzzer.h"

/*
 * 有源蜂鸣器接 PA6，低电平响。
 * 报警逻辑在 App 的监控任务里统一处理（体温高温持续响、血氧偏低间歇响），
 * 驱动层只提供开关。
 */

void Buzzer_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;

	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_6;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	Buzzer_OFF();
}

void Buzzer_ON(void)
{
	GPIO_ResetBits(GPIOA, GPIO_Pin_6);
}

void Buzzer_OFF(void)
{
	GPIO_SetBits(GPIOA, GPIO_Pin_6);
}

void Buzzer_Set(uint8_t On)
{
	if (On) { Buzzer_ON(); }
	else    { Buzzer_OFF(); }
}
