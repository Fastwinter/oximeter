#include "stm32f10x.h"
#include "HC05.h"
#include "FreeRTOS.h"
#include "task.h"

/*
 * HC-05 蓝牙模块，接 USART1：
 *   PA9  -> 模块 RXD
 *   PA10 <- 模块 TXD
 * 9600 8N1。
 *
 * 发送改成「环形缓冲 + TXE 中断」：
 * 任务只把字节塞进 256 字节缓冲就返回，实际移位由 USART1 中断完成。
 * 这样 1Hz 上报一帧不会再阻塞任务 30~40ms。
 * 中断优先级设为 12（低于 configMAX_SYSCALL_INTERRUPT_PRIORITY=11），
 * 因此 taskENTER_CRITICAL() 能屏蔽它，环形缓冲不需要额外关总中断。
 * 接收暂未使用，留给以后做命令通道。
 */

#define HC05_TX_BUFFER_SIZE 256

static volatile uint8_t  s_TxBuffer[HC05_TX_BUFFER_SIZE];
static volatile uint16_t s_TxHead = 0;
static volatile uint16_t s_TxTail = 0;
static volatile uint16_t s_TxCount = 0;

void HC05_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	USART_InitTypeDef USART_InitStructure;
	NVIC_InitTypeDef NVIC_InitStructure;

	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);

	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_9;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	USART_InitStructure.USART_BaudRate = 9600;
	USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
	USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
	USART_InitStructure.USART_Parity = USART_Parity_No;
	USART_InitStructure.USART_StopBits = USART_StopBits_1;
	USART_InitStructure.USART_WordLength = USART_WordLength_8b;
	USART_Init(USART1, &USART_InitStructure);

	s_TxHead = 0;
	s_TxTail = 0;
	s_TxCount = 0;

	USART_Cmd(USART1, ENABLE);

	NVIC_InitStructure.NVIC_IRQChannel = USART1_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 12;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
}

/*
 * 非阻塞发送：只入队，TXE 中断负责真正写 USART_DR。
 * 缓冲满时丢弃本字节（1Hz 一帧约 40 字节，256 字节足够）。
 */
void HC05_SendByte(uint8_t Byte)
{
	taskENTER_CRITICAL();

	if (s_TxCount < HC05_TX_BUFFER_SIZE)
	{
		s_TxBuffer[s_TxHead] = Byte;
		s_TxHead = (uint16_t)((s_TxHead + 1u) % HC05_TX_BUFFER_SIZE);
		s_TxCount++;
		USART_ITConfig(USART1, USART_IT_TXE, ENABLE);
	}

	taskEXIT_CRITICAL();
}

void HC05_SendString(const char *String)
{
	while (*String != '\0')
	{
		HC05_SendByte((uint8_t)(*String));
		String++;
	}
}

/* USART1 TXE 中断：从环形缓冲取一个字节写入数据寄存器 */
void USART1_IRQHandler(void)
{
	if (USART_GetITStatus(USART1, USART_IT_TXE) != RESET)
	{
		if (s_TxCount > 0)
		{
			USART_SendData(USART1, (uint16_t)s_TxBuffer[s_TxTail]);
			s_TxTail = (uint16_t)((s_TxTail + 1u) % HC05_TX_BUFFER_SIZE);
			s_TxCount--;
		}
		else
		{
			USART_ITConfig(USART1, USART_IT_TXE, DISABLE);
		}
	}
}

/* 不用 printf/sprintf：省 Flash、省栈，也不受 microlib 非线程安全影响 */

static char *AppendString(char *p, const char *s)
{
	while (*s != '\0')
	{
		*p = *s;
		p++;
		s++;
	}
	return p;
}

static char *AppendUInt(char *p, uint16_t Value)
{
	char Tmp[5];
	uint8_t n = 0;

	if (Value == 0)
	{
		*p = '0';
		return p + 1;
	}

	while (Value > 0)
	{
		Tmp[n] = (char)('0' + (Value % 10u));
		n++;
		Value = (uint16_t)(Value / 10u);
	}
	while (n > 0)
	{
		n--;
		*p = Tmp[n];
		p++;
	}
	return p;
}

/* 输出形如 -12.3 / 36.5，输入单位 0.1°C */
static char *AppendTemp(char *p, int16_t TempX10)
{
	uint16_t Abs;

	if (TempX10 < 0)
	{
		*p = '-';
		p++;
		Abs = (uint16_t)(-(int32_t)TempX10);
	}
	else
	{
		Abs = (uint16_t)TempX10;
	}

	p = AppendUInt(p, (uint16_t)(Abs / 10u));
	*p = '.';
	p++;
	*p = (char)('0' + (Abs % 10u));
	return p + 1;
}

void HC05_Report(int16_t TempX10, uint8_t HR, uint8_t SpO2,
                 uint8_t Finger, uint8_t AlarmMask)
{
	char Buffer[64];
	char *p = Buffer;

	p = AppendString(p, "T=");
	p = AppendTemp(p, TempX10);

	p = AppendString(p, ",HR=");
	p = AppendUInt(p, HR);

	p = AppendString(p, ",SPO2=");
	p = AppendUInt(p, SpO2);

	p = AppendString(p, ",F=");
	p = AppendUInt(p, Finger);

	p = AppendString(p, ",AL=");
	p = AppendUInt(p, AlarmMask);

	p = AppendString(p, "\r\n");
	*p = '\0';

	HC05_SendString(Buffer);
}
