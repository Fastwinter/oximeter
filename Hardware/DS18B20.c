#include "stm32f10x.h"                  // Device header
#include "Delay.h"

#define DS18B20_W(x)  GPIO_WriteBit(GPIOA, GPIO_Pin_3, (BitAction)(x))
#define DS18B20_R()    GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_3)

void DS18B20_OutInit(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA,ENABLE);
	
	GPIO_InitStructure.GPIO_Mode=GPIO_Mode_Out_OD;
	GPIO_InitStructure.GPIO_Pin=GPIO_Pin_3;
	GPIO_InitStructure.GPIO_Speed=GPIO_Speed_50MHz;
	GPIO_Init(GPIOA,&GPIO_InitStructure);
}

void DS18B20_InInit(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA,ENABLE);
	
	GPIO_InitStructure.GPIO_Mode=GPIO_Mode_IPU;
	GPIO_InitStructure.GPIO_Pin=GPIO_Pin_3;
	GPIO_InitStructure.GPIO_Speed=GPIO_Speed_50MHz;
	GPIO_Init(GPIOA,&GPIO_InitStructure);
}

void DS18B20_Init(void)
{
	DS18B20_OutInit();
	DS18B20_W(1);
}

uint8_t DS18B20_Reset(void)
{
	uint8_t Ack;
	
	DS18B20_OutInit();
	DS18B20_W(0);
	Delay_us(480);
	DS18B20_W(1);
	Delay_us(60);
	
	DS18B20_InInit();
	Ack=DS18B20_R();
	Delay_us(420);
	
	return Ack;
}

void DS18B20_WriteBit(uint8_t Bit)
{
	DS18B20_OutInit();
	DS18B20_W(0);
	
	if(Bit)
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
}

uint8_t DS18B20_ReadBit(void)
{
	uint8_t Bit;
	
	DS18B20_OutInit();
	DS18B20_W(0);
	Delay_us(3);
	DS18B20_W(1);
	
	DS18B20_InInit();
	Delay_us(10);
	Bit=DS18B20_R();
	Delay_us(50);
	
	return Bit;
}

void DS18B20_WriteByte(uint8_t Byte)
{
	uint8_t i;
	for(i=0;i<8;i++)
	{
		DS18B20_WriteBit(Byte&(0x01<<i));
	}
}

uint8_t DS18B20_ReadByte(void)
{
	uint8_t i,Byte=0;
	for(i=0;i<8;i++)
	{
		if(DS18B20_ReadBit()){Byte |= (0x01 << i);}
	}
	return Byte;
}

void DS18B20_TempConvert(void)
{
	DS18B20_Reset();
	DS18B20_WriteByte(0xCC);
	DS18B20_WriteByte(0x44);	
}

uint8_t DS18B20_ReadTemp(int16_t *Temp)
{
	uint8_t Byte_L,Byte_H;
	int16_t Temp_RawData;
	
	if(DS18B20_Reset()!=0){return 0;}
	
	DS18B20_WriteByte(0xCC);
	DS18B20_WriteByte(0xBE);
	Byte_L=DS18B20_ReadByte();
	Byte_H=DS18B20_ReadByte();
	
	Temp_RawData=(int16_t)((uint16_t)Byte_H<<8|Byte_L);
	
	*Temp=(int16_t)(Temp_RawData*10/16);
	
	return 1;
}
