#include "stm32f10x.h"                  // Device header
#include "MAX30102.h"
#include "MyI2C.h"
#include "Delay.h"
#include "OLED.h"

uint8_t MAX30102_Write(uint8_t Address, uint8_t Data) //成功返回1，中途步骤出错返回0
{
	MyI2C_Start();
	MyI2C_SendByte(MAX30102_ADDR_W);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0; }
	MyI2C_SendByte(Address);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0; }
	MyI2C_SendByte(Data);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0; }
	MyI2C_Stop();
	return 1;
}

uint8_t MAX30102_Read(uint8_t Address, uint8_t *Data)
{
	uint8_t Temp;

	MyI2C_Start();
	MyI2C_SendByte(MAX30102_ADDR_W);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0; }
	MyI2C_SendByte(Address);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0; }

	MyI2C_Start();                     
	MyI2C_SendByte(MAX30102_ADDR_R);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0; }
	Temp = MyI2C_ReceiveByte();
	MyI2C_SendAck(1);                   
	MyI2C_Stop();

	*Data = Temp;
	return 1;
}

uint8_t MAX30102_Read_ID(void)  //应读到0x15
{
	uint8_t ID_Data=0;
	MAX30102_Read(MAX30102_PART_ID,&ID_Data);
	return ID_Data;
}

uint8_t MAX30102_Init(void)  //1成功，0失败
{
	uint8_t temp,reset_wait;
	if(MAX30102_Read_ID() == 0x15)
	{		
		MAX30102_Write(MAX30102_MODE_CONFIG,MAX30102_MODE_RESET);  
		
		Delay_ms(100);
		for(reset_wait=50;reset_wait>0;reset_wait--) //等待芯片重置
		{
			Delay_ms(2);
			MAX30102_Read(MAX30102_MODE_CONFIG,&temp);
			if((temp&0x40)==0){break;}
		}
		if(reset_wait==0){return 0;}
		
		MAX30102_Write(MAX30102_W_PTR,0x00);   //清除残留数据
		MAX30102_Write(MAX30102_OVER_COUNTER,0x00);
		MAX30102_Write(MAX30102_R_PTR,0x00);
		
		MAX30102_Write(MAX30102_FIFO_CONFIG,MAX30102_FIFO_CONFIG_VAL); 
		
		MAX30102_Write(MAX30102_SPO2_CONFIG,MAX30102_SPO2_CONFIG_VAL);
		
		MAX30102_Write(MAX30102_LED_RED,MAX30102_RED_LED_VAL); 
		MAX30102_Write(MAX30102_LED_IR,MAX30102_IR_LED_VAL);
		
        MAX30102_Write(MAX30102_MODE_CONFIG,MAX30102_MODE_SPO2);		
	}
	else
	{
		return 0;
	}
	return 1;
}

uint8_t MAX30102_FIFO_Sample(void)
{
	uint8_t R_Location,W_Location;
	
	if(MAX30102_Read(MAX30102_W_PTR,&W_Location)==0){return 0xFF;} //芯片写到哪
	if(MAX30102_Read(MAX30102_R_PTR,&R_Location)==0){return 0xFF;} //我读到哪
	
	return ((uint8_t)(W_Location-R_Location)&0x1F);//返回待读样本数
	
}

uint8_t MAX30102_Read_FIFO(uint32_t *Red_Data,uint32_t *Ir_Data)
{
	uint8_t i;
	uint8_t Raw_Data[6];
	
	MyI2C_Start();
	MyI2C_SendByte(MAX30102_ADDR_W);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0;}
	MyI2C_SendByte(MAX30102_FIFO_DATA);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0;}

	MyI2C_Start();                     
	MyI2C_SendByte(MAX30102_ADDR_R);
	if(MyI2C_ReceiveAck()){ MyI2C_Stop(); return 0;}
	
	for(i=0;i<5;i++)
	{
		Raw_Data[i]=MyI2C_ReceiveByte();
		MyI2C_SendAck(0);
	}
	Raw_Data[5]=MyI2C_ReceiveByte();
	MyI2C_SendAck(1);
	MyI2C_Stop();
		
	*Red_Data=((uint32_t)Raw_Data[0]<<10|(uint32_t)Raw_Data[1]<<2)|(Raw_Data[2]>>6);
	*Ir_Data=((uint32_t)Raw_Data[3]<<10|(uint32_t)Raw_Data[4]<<2)|(Raw_Data[5]>>6);
	
	return 1;
}

float Ir_DC; //红外直流分量
static int32_t Ir_Pulse_Window[Pulse_WindowNum];  //交流滑动窗口，用来存放脉搏样本
static uint8_t Ir_Pulse_Windowx=0; //窗口下标
float  PP_Value=0.0f; //峰峰值
static int32_t Ir_LastSample1=0;  //上一个样本
static int32_t Ir_LastSample2=0;  //上上个样本
static uint16_t HB_SampleCounter = 0; //距离上一次心跳的样本数
static uint8_t  HB_Seen= 0;    //是否已捕捉到第一个心跳
static uint16_t RR_Interval[RR_Average_Num]={0};  //存储最近几次RR间隔，用来求平均值
static uint16_t RR_Sum = 0;           //RR之和
static uint8_t  RR_Intervalx=0;   //写入的间隔索引下标
static uint8_t  RR_Intervaln;  //已收集到的有效的间隔个数
uint16_t HB_Count = 0;   //心跳数
uint8_t  HeartRate = 0;   //心率         
uint8_t MAX30102_HeartRate(uint32_t Ir)
{
	int32_t Ir_Pulse,Ir_Pulse_Max,Ir_Pulse_Min;
	uint8_t i;
	float Ir_Pulse_Thr; //波峰阈值
	uint16_t RR=0;   //心跳间期
	uint16_t BPM=0;  
	
	if(Ir_DC<1.0f){Ir_DC=(float)Ir;}
	Ir_DC=0.95f*Ir_DC+0.05f*Ir;  //等式右边的DC是上一个样本的，Ir是这一次采样所得
	
	Ir_Pulse=(int32_t)(Ir_DC-(float)Ir); //脉搏
	
	Ir_Pulse_Window[Ir_Pulse_Windowx]=Ir_Pulse;
	Ir_Pulse_Windowx=(uint8_t)((Ir_Pulse_Windowx+1)%Pulse_WindowNum); //数组循环
	
	Ir_Pulse_Max=Ir_Pulse_Min=Ir_Pulse_Window[0];
	for(i=0;i<Pulse_WindowNum;i++)
	{
		if(Ir_Pulse_Window[i]>Ir_Pulse_Max){Ir_Pulse_Max=Ir_Pulse_Window[i];}
		if(Ir_Pulse_Window[i]<Ir_Pulse_Min){Ir_Pulse_Min=Ir_Pulse_Window[i];}
	}
	
	PP_Value=(float)(Ir_Pulse_Max-Ir_Pulse_Min); 
	
	if(PP_Value<Ir_PP_Thr_Min)  //波峰判断与阈值自适应
	{
		Ir_Pulse_Thr=1.0e9f;
	}
	else
	{
		Ir_Pulse_Thr=(float)Ir_Pulse_Min+0.7f*PP_Value;
	}
	 
	if(Ir_LastSample1>Ir_LastSample2&&Ir_LastSample1>=Ir_Pulse&&
		(float)Ir_LastSample1>Ir_Pulse_Thr&&HB_SampleCounter>HB_Refractory)//等够一段时间度过不应期才计入心跳
	{
		HB_Count++;   //检测到峰值心跳数+1
		
		if(HB_Seen)
		{
			RR=HB_SampleCounter;
			
			RR_Sum-=RR_Interval[RR_Intervalx]; //覆盖旧样本
			RR_Interval[RR_Intervalx]=RR;
			RR_Sum+=RR;
			RR_Intervalx=(uint8_t)((RR_Intervalx+1)%RR_Average_Num);
			if(RR_Intervaln<RR_Average_Num){RR_Intervaln++;}
			
			BPM=(uint16_t)((60u*HB_FS*RR_Intervaln+RR_Sum/2u)/RR_Sum);
			if(BPM>=30&&BPM<=220){HeartRate=(uint8_t)BPM;}
		}
		HB_Seen=1;
		HB_SampleCounter=0;
	}
	Ir_LastSample2=Ir_LastSample1;
	Ir_LastSample1=Ir_Pulse;
	
	if(HB_SampleCounter<0xFFFFu){HB_SampleCounter++;}
	if(HB_Seen&&HB_SampleCounter>(HB_FS*8u))
	{
		HeartRate=0;
		HB_SampleCounter=0;
		RR_Intervalx=0;
		RR_Intervaln=0;
		RR_Sum=0;
		HB_Seen=0;
		for(i = 0;i < RR_Average_Num;i++)
		{
		RR_Interval[i]=0;
		}
	}
	return HeartRate;
}

static int32_t Red_Pulse_Window[Pulse_WindowNum];  //交流滑动窗口，用来存放样本
static uint8_t Red_Pulse_Windowx=0; //窗口下标
float Red_PP=0.0f;
float Ratio_R = 0.0f;
float SPO2    = 0.0f;
uint8_t MAX30102_SPO2(uint32_t Red)
{
	static float Red_DC = 0.0f;
	int32_t Red_Pulse,Red_Pulse_Max,Red_Pulse_Min;
	float AC_Red,AC_Ir;
	uint8_t i;
	float R_Now;
	static uint8_t Red_Filled = 0;
	if(Red_DC<1.0f){Red_DC=(float)Red;}
	Red_DC=0.95f*Red_DC+0.05f*Red;  //等式右边的DC是上一个样本的，Ir是这一次采样所得

	Red_Pulse=(int32_t)((float)Red-Red_DC);
	
	Red_Pulse_Window[Red_Pulse_Windowx]=Red_Pulse;
	Red_Pulse_Windowx=(uint8_t)((Red_Pulse_Windowx+1)%Pulse_WindowNum);
	
	if(Red_Filled < Pulse_WindowNum)
	{
		Red_Filled++;
		return (uint8_t)SPO2;             /* 返回上一次的值（初始是 0） */
	}
	
	Red_Pulse_Max=Red_Pulse_Min=Red_Pulse_Window[0];
	
	for(i=0;i<Pulse_WindowNum;i++)
	{
		if(Red_Pulse_Window[i]>Red_Pulse_Max){Red_Pulse_Max=Red_Pulse_Window[i];}
		if(Red_Pulse_Window[i]<Red_Pulse_Min){Red_Pulse_Min=Red_Pulse_Window[i];}
	}
	Red_PP=(float)(Red_Pulse_Max-Red_Pulse_Min);
	
	if(Red_DC>1000.0f&&Ir_DC>1000.0f&&Red_PP>10.0f&&PP_Value>20.0f)
	{
		AC_Red=Red_PP  / Red_DC;     
		AC_Ir =PP_Value / Ir_DC;  
		R_Now  = AC_Red / AC_Ir;
		if(Ratio_R < 0.01f){ Ratio_R = R_Now; }
		Ratio_R = 0.98f * Ratio_R + 0.02f * R_Now; 
		SPO2 = -45.060f * Ratio_R * Ratio_R + 30.354f * Ratio_R + 94.845f;
		
		if(SPO2 > 100.0f){ SPO2 = 100.0f; }
		if(SPO2 < 0.0f)  { SPO2 = 0.0f; }
	}
	else
	{
		if(Red_DC < 1000.0f || Ir_DC < 1000.0f)
		{
			SPO2 = 0.0f;
			Ratio_R = 0.0f;
			Red_Filled=0;
		}
	}
	return (uint8_t)SPO2;
}
