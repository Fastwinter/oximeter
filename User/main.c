#include "stm32f10x.h"
#include "Delay.h"
#include "OLED.h"
#include "App.h"
#include "FreeRTOS.h"
#include "task.h"

/*
 * main 只做三件事：
 *   1. 初始化时基（DWT）和 NVIC 分组；
 *   2. 初始化 OLED 并打印启动画面；
 *   3. 交给 App_Init() 做外设自检/建任务，然后启动调度器。
 *
 * 具体业务都在 App/ 里，main.c 不再直接操作传感器。
 */

/* 栈溢出钩子：configCHECK_FOR_STACK_OVERFLOW == 2 时启用。
 * 任务切换时检查栈末尾填充图案（0xA5A5A5A5）是否被破坏、栈指针是否越界。
 * 触发说明某个任务栈给小了；调试时在这里下断点，看 pcTaskName 就知道是谁。
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
	(void)xTask;
	(void)pcTaskName;

	taskDISABLE_INTERRUPTS();
	for (;;)
	{
	}
}

/* 动态分配失败钩子 */
void vApplicationMallocFailedHook(void)
{
	taskDISABLE_INTERRUPTS();
	for (;;)
	{
	}
}

/* 断言失败钩子：把文件和行号留在全局变量里，调试器可以直接看 */
volatile const char *g_AssertFile;
volatile unsigned long g_AssertLine;

void vAssertCalled(const char *pcFile, unsigned long ulLine)
{
	g_AssertFile = pcFile;
	g_AssertLine = ulLine;

	taskDISABLE_INTERRUPTS();
	for (;;)
	{
	}
}

int main(void)
{
	Delay_Init();
	NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

	OLED_Init();
	OLED_Clear();
	OLED_ShowString(1, 1, "Oximeter");
	OLED_ShowString(2, 1, "Booting...");
	OLED_Refresh();

	/* 外设自检 + 创建任务 */
	App_Init();

	/* 启动 FreeRTOS，正常情况下不返回 */
	vTaskStartScheduler();

	for (;;)
	{
	}
}
