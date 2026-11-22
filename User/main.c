#include "stm32f10x.h"                  // Device header
#include "Delay.h"
#include "OLED.h"
#include "MyI2C.h"
#include "MAX30102.h"
#include "DS18B20.h"
#include "Buzzer.h"
#include "HC05.h"
#include "FreeRTOS.h"
#include "task.h"

/*栈溢出钩子：configCHECK_FOR_STACK_OVERFLOW == 2 时启用。
 *任务切换时检查栈末尾填充图案（0xA5A5A5A5）是否被破坏、栈指针是否越界。
 *触发说明某个任务栈给小了。
 *调试时在这里下断点，看 pcTaskName 就知道是谁溢出的。
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask,char *pcTaskName)
{
	(void)xTask;
	(void)pcTaskName;
	
	taskDISABLE_INTERRUPTS();
	for(;;)
	{
	}
}
/*动态分配失败钩子*/
void vApplicationMallocFailedHook( void )
{
    taskDISABLE_INTERRUPTS();
    for( ;; )
    {
    }
}

/*断言失败钩子*/
void vAssertCalled( const char * pcFile, unsigned long ulLine )
{
    ( void ) pcFile;
    ( void ) ulLine;

    taskDISABLE_INTERRUPTS();
    for( ;; )
    {
    }
}


int16_t Temp;

void Task_Temp(void *param)
{
	
	(void)param;
	
	while(1)
	{
		__disable_irq();
		DS18B20_TempConvert();
		__enable_irq();
		
		vTaskDelay(750);
		
		__disable_irq();
		DS18B20_ReadTemp(&Temp);
		__enable_irq();

		if(Temp > 380)   
		{
			Buzzer_ON();
		}
		else
		{
			Buzzer_OFF();
		}
		
		OLED_ShowNum(4,6, Temp/10, 2);
		OLED_ShowString(4,8,".");
		OLED_ShowNum(4,9, Temp%10, 1);
		
		vTaskDelay(250);
	}
}

void Task_Max(void *param)
{
	uint8_t Sample;
	uint32_t Red_RawData,Ir_RawData;
	(void)param;
	
	while(1)
	{
		Sample=MAX30102_FIFO_Sample();
		
		while(Sample>0)
		{
			if(MAX30102_Read_FIFO(&Red_RawData, &Ir_RawData) == 0){ break; }
			HeartRate=MAX30102_HeartRate(Ir_RawData);
			SPO2=MAX30102_SPO2(Red_RawData);
			Sample--;
		}
		OLED_ShowNum(2,4,HeartRate,3);
		OLED_ShowNum(3,6,(uint32_t)SPO2,3);
		
		vTaskDelay(10);  
	}
}

void Task_Send(void *param)
{
	(void)param;
	
	while(1)
	{
		HC05_SendData(Temp, HeartRate, (uint8_t)SPO2);
		vTaskDelay(1000);               
	}
}
uint8_t ID;
int main(void)
{	
	Delay_Init();
	NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);
	
	
	OLED_Init();
	MyI2C_Init();
	DS18B20_Init();
	DS18B20_Reset();
	
 	while(MAX30102_Init()==0)
	{
		OLED_ShowString(1, 1, "INIT ERR");
		Delay_ms(500);
	}
	
	Buzzer_Init();
	HC05_Init();
	OLED_Clear();
	
	ID = MAX30102_Read_ID();
	OLED_ShowHexNum(1,1,ID,3);
	OLED_ShowString(2,1,"HR:");
	OLED_ShowString(3,1,"SPO2:");
	OLED_ShowString(4,1,"Temp:");
	
	if( xTaskCreate(Task_Temp, "Temp", 256, NULL, 3, NULL) != pdPASS ) { vAssertCalled(__FILE__, __LINE__); }
	if( xTaskCreate(Task_Max,  "Max",  256, NULL, 2, NULL) != pdPASS ) { vAssertCalled(__FILE__, __LINE__); }
	if( xTaskCreate(Task_Send, "Send", 256, NULL, 1, NULL) != pdPASS ) { vAssertCalled(__FILE__, __LINE__); }
	
	vTaskStartScheduler();
	while(1){}
}
