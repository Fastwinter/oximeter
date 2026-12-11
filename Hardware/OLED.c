#include "stm32f10x.h"
#include "OLED.h"
#include "OLED_Font.h"

/*
 * SSD1306 显存镜像。
 * 所有绘制函数只改显存（内存操作，微秒级），由显示任务统一调用
 * OLED_RefreshDirty() 推到屏幕。这样多个任务不会在 I2C 事务中间插入，
 * 也不会出现“画了一半就被刷到屏幕”的撕裂。
 */

#define OLED_PAGES      8
#define OLED_WIDTH      128
#define OLED_LINE_COUNT 4
#define OLED_COL_COUNT  16

static uint8_t OLED_fb[OLED_PAGES][OLED_WIDTH];
static uint8_t OLED_dirty[OLED_PAGES];

#define OLED_FONT_COUNT ((uint8_t)(sizeof(OLED_F8x16) / sizeof(OLED_F8x16[0])))

/*引脚配置*/
#define OLED_W_SCL(x)		GPIO_WriteBit(GPIOB, GPIO_Pin_10, (BitAction)(x))
#define OLED_W_SDA(x)		GPIO_WriteBit(GPIOB, GPIO_Pin_11, (BitAction)(x))

static void OLED_MarkDirty(uint8_t Page)
{
	OLED_dirty[Page] = 1;
}

/*引脚初始化*/
static void OLED_I2C_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_OD;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10 | GPIO_Pin_11;
	GPIO_Init(GPIOB, &GPIO_InitStructure);

	OLED_W_SCL(1);
	OLED_W_SDA(1);
}

static void OLED_I2C_Start(void)
{
	OLED_W_SDA(1);
	OLED_W_SCL(1);
	OLED_W_SDA(0);
	OLED_W_SCL(0);
}

static void OLED_I2C_Stop(void)
{
	OLED_W_SDA(0);
	OLED_W_SCL(1);
	OLED_W_SDA(1);
}

static void OLED_I2C_SendByte(uint8_t Byte)
{
	uint8_t i;
	for (i = 0; i < 8; i++)
	{
		OLED_W_SDA(!!(Byte & (0x80 >> i)));
		OLED_W_SCL(1);
		OLED_W_SCL(0);
	}
	OLED_W_SCL(1);	/*额外的一个时钟，不处理应答信号*/
	OLED_W_SCL(0);
}

static void OLED_WriteCommand(uint8_t Command)
{
	OLED_I2C_Start();
	OLED_I2C_SendByte(0x78);		/*从机地址*/
	OLED_I2C_SendByte(0x00);		/*写命令*/
	OLED_I2C_SendByte(Command);
	OLED_I2C_Stop();
}

/*
 * 把显存的一整页推给 OLED。
 * 一次 I2C 事务发送「页地址 + 列地址 + 128 字节数据」，
 * 相比逐字节发（128 次事务），省掉 127 次 Start/Stop。
 */
static void OLED_RefreshPage(uint8_t Page)
{
	uint8_t i;

	OLED_WriteCommand(0xB0 | Page);	/*页地址*/
	OLED_WriteCommand(0x10);		/*列地址高四位 = 0*/
	OLED_WriteCommand(0x00);		/*列地址低四位 = 0（0x40 是设置起始行，不是列地址）*/

	OLED_I2C_Start();
	OLED_I2C_SendByte(0x78);		/*从机地址*/
	OLED_I2C_SendByte(0x40);		/*数据模式*/

	for (i = 0; i < OLED_WIDTH; i++)
	{
		OLED_I2C_SendByte(OLED_fb[Page][i]);
	}
	OLED_I2C_Stop();
}

void OLED_Refresh(void)
{
	uint8_t Page;
	for (Page = 0; Page < OLED_PAGES; Page++)
	{
		OLED_RefreshPage(Page);
		OLED_dirty[Page] = 0;
	}
}

/*
 * 只刷新内容发生变化的页。
 * 显示任务每 200ms 重画一遍界面，但通常只有一两个页真的变了，
 * 这样大部分时间只发 2~3 页，而不是整屏 8 页。
 */
void OLED_RefreshDirty(void)
{
	uint8_t Page;
	for (Page = 0; Page < OLED_PAGES; Page++)
	{
		if (OLED_dirty[Page])
		{
			OLED_RefreshPage(Page);
			OLED_dirty[Page] = 0;
		}
	}
}

/**
  * @brief  OLED清屏
  */
void OLED_Clear(void)
{
	uint8_t Page, i;
	for (Page = 0; Page < OLED_PAGES; Page++)
	{
		for (i = 0; i < OLED_WIDTH; i++)
		{
			if (OLED_fb[Page][i] != 0x00)
			{
				OLED_fb[Page][i] = 0x00;
				OLED_MarkDirty(Page);
			}
		}
	}
}

/**
  * @brief  OLED清除一整行（16 个字符宽）
  * @param  Line 行位置，范围：1~4
  */
void OLED_ClearLine(uint8_t Line)
{
	uint8_t Page, i;

	if (Line < 1 || Line > OLED_LINE_COUNT) { return; }

	Page = (uint8_t)((Line - 1) * 2);
	for (i = 0; i < OLED_WIDTH; i++)
	{
		if (OLED_fb[Page][i] != 0x00)
		{
			OLED_fb[Page][i] = 0x00;
			OLED_MarkDirty(Page);
		}
		if (OLED_fb[Page + 1][i] != 0x00)
		{
			OLED_fb[Page + 1][i] = 0x00;
			OLED_MarkDirty((uint8_t)(Page + 1));
		}
	}
}

/**
  * @brief  OLED显示一个字符
  * @param  Line 行位置，范围：1~4
  * @param  Column 列位置，范围：1~16
  * @param  Char 要显示的一个字符，范围：ASCII可见字符
  * @note   越界或不可显示字符不会写坏显存，统一显示为 '?'
  */
void OLED_ShowChar(uint8_t Line, uint8_t Column, char Char)
{
	uint8_t i, Page, Col, Index;
	const uint8_t *Glyph;

	if (Line < 1 || Line > OLED_LINE_COUNT) { return; }
	if (Column < 1 || Column > OLED_COL_COUNT) { return; }

	Index = (uint8_t)((uint8_t)Char - (uint8_t)' ');
	if (Index >= OLED_FONT_COUNT)
	{
		Index = (uint8_t)((uint8_t)'?' - (uint8_t)' ');
	}

	Glyph = OLED_F8x16[Index];
	Page = (uint8_t)((Line - 1) * 2);
	Col = (uint8_t)((Column - 1) * 8);

	for (i = 0; i < 8; i++)
	{
		if (OLED_fb[Page][Col + i] != Glyph[i])
		{
			OLED_fb[Page][Col + i] = Glyph[i];
			OLED_MarkDirty(Page);
		}
		if (OLED_fb[Page + 1][Col + i] != Glyph[i + 8])
		{
			OLED_fb[Page + 1][Col + i] = Glyph[i + 8];
			OLED_MarkDirty((uint8_t)(Page + 1));
		}
	}
}

/**
  * @brief  OLED显示字符串
  * @param  Line 起始行位置，范围：1~4
  * @param  Column 起始列位置，范围：1~16
  * @param  String 要显示的字符串，超出 16 列的部分自动截断
  */
void OLED_ShowString(uint8_t Line, uint8_t Column, const char *String)
{
	uint8_t i;

	for (i = 0; String[i] != '\0'; i++)
	{
		if (Column + i > OLED_COL_COUNT) { break; }
		OLED_ShowChar(Line, (uint8_t)(Column + i), String[i]);
	}
}

/**
  * @brief  OLED显示数字（十进制，正数，前导补 PadChar）
  * @param  PadChar 前导填充字符，' ' 表示右对齐，'0' 表示补零
  */
void OLED_ShowNumPad(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length, char PadChar)
{
	uint8_t i;
	uint32_t Divisor = 1;
	uint8_t Started = 0;

	if (Length == 0) { return; }
	if (Length > 10) { Length = 10; }   /* 10 位十进制刚好覆盖 uint32 */

	for (i = 1; i < Length; i++)
	{
		Divisor *= 10;
	}

	for (i = 0; i < Length; i++)
	{
		uint8_t Digit = (uint8_t)((Number / Divisor) % 10);

		if (Digit != 0) { Started = 1; }

		if (Started || i == (uint8_t)(Length - 1))
		{
			OLED_ShowChar(Line, (uint8_t)(Column + i), (char)('0' + Digit));
		}
		else
		{
			OLED_ShowChar(Line, (uint8_t)(Column + i), PadChar);
		}
		Divisor /= 10;
	}
}

/**
  * @brief  OLED显示数字（十进制，正数，前导补零）
  */
void OLED_ShowNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length)
{
	OLED_ShowNumPad(Line, Column, Number, Length, '0');
}

/**
  * @brief  OLED显示数字（十进制，带符号数）
  */
void OLED_ShowSignedNum(uint8_t Line, uint8_t Column, int32_t Number, uint8_t Length)
{
	uint32_t Abs;

	if (Number < 0)
	{
		OLED_ShowChar(Line, Column, '-');
		/* 先 +1 再取反，避免 INT32_MIN 取反溢出 */
		Abs = (uint32_t)(-(Number + 1)) + 1u;
	}
	else
	{
		OLED_ShowChar(Line, Column, '+');
		Abs = (uint32_t)Number;
	}
	OLED_ShowNumPad(Line, (uint8_t)(Column + 1), Abs, Length, '0');
}

/**
  * @brief  OLED显示数字（十六进制，正数）
  */
void OLED_ShowHexNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length)
{
	uint8_t i, SingleNumber;
	uint32_t Divisor = 1;

	if (Length == 0) { return; }
	if (Length > 8) { Length = 8; }     /* 8 位十六进制刚好覆盖 uint32 */

	for (i = 1; i < Length; i++)
	{
		Divisor *= 16;
	}

	for (i = 0; i < Length; i++)
	{
		SingleNumber = (uint8_t)((Number / Divisor) % 16);
		if (SingleNumber < 10)
		{
			OLED_ShowChar(Line, (uint8_t)(Column + i), (char)('0' + SingleNumber));
		}
		else
		{
			OLED_ShowChar(Line, (uint8_t)(Column + i), (char)(SingleNumber - 10 + 'A'));
		}
		Divisor /= 16;
	}
}

/**
  * @brief  OLED显示数字（二进制，正数）
  */
void OLED_ShowBinNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length)
{
	uint8_t i;

	if (Length > 32) { Length = 32; }

	for (i = 0; i < Length; i++)
	{
		OLED_ShowChar(Line, (uint8_t)(Column + i),
		              (char)((Number >> (Length - i - 1)) & 0x01u) + '0');
	}
}

/**
  * @brief  OLED初始化
  */
void OLED_Init(void)
{
	uint32_t i, j;

	for (i = 0; i < 1000; i++)			/*上电延时*/
	{
		for (j = 0; j < 1000; j++);
	}

	OLED_I2C_Init();

	OLED_WriteCommand(0xAE);	/*关闭显示*/

	OLED_WriteCommand(0xD5);	/*设置显示时钟分频比/振荡器频率*/
	OLED_WriteCommand(0x80);

	OLED_WriteCommand(0xA8);	/*设置多路复用率*/
	OLED_WriteCommand(0x3F);

	OLED_WriteCommand(0xD3);	/*设置显示偏移*/
	OLED_WriteCommand(0x00);

	OLED_WriteCommand(0x40);	/*设置显示开始行*/

	OLED_WriteCommand(0xA1);	/*设置左右方向，0xA1正常 0xA0左右反置*/

	OLED_WriteCommand(0xC8);	/*设置上下方向，0xC8正常 0xC0上下反置*/

	OLED_WriteCommand(0xDA);	/*设置COM引脚硬件配置*/
	OLED_WriteCommand(0x12);

	OLED_WriteCommand(0x81);	/*设置对比度控制*/
	OLED_WriteCommand(0xCF);

	OLED_WriteCommand(0xD9);	/*设置预充电周期*/
	OLED_WriteCommand(0xF1);

	OLED_WriteCommand(0xDB);	/*设置VCOMH取消选择级别*/
	OLED_WriteCommand(0x30);

	OLED_WriteCommand(0xA4);	/*设置整个显示打开/关闭*/

	OLED_WriteCommand(0xA6);	/*设置正常/倒转显示*/

	OLED_WriteCommand(0x8D);	/*设置充电泵*/
	OLED_WriteCommand(0x14);

	OLED_WriteCommand(0xAF);	/*开启显示*/

	OLED_Clear();
	OLED_Refresh();
}
