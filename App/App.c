#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "string.h"

#include "App.h"
#include "AppConfig.h"
#include "Vitals.h"

#include "MyI2C.h"
#include "OLED.h"
#include "MAX30102.h"
#include "DS18B20.h"
#include "Buzzer.h"
#include "HC05.h"
#include "Delay.h"
#include "stm32f10x_iwdg.h"
#include "stm32f10x_dbgmcu.h"

/*
 * 应用层任务划分（数值越大优先级越高）：
 *
 *   Sensor   4   50ms  独占 MAX30102，突发读 FIFO、算心率/血氧
 *   Temp     3   1s    独占 DS18B20，转换/读取体温
 *   Monitor  2   100ms 读取共享快照，做报警判断，驱动蜂鸣器
 *   Display  1   200ms 唯一操作 OLED 的任务
 *   Comm     1   1s    通过 HC-05 上报一帧数据
 *
 * 每个外设只有一个“所有者任务”，任务之间只通过 Vitals 快照交换数据，
 * 因此不再需要给 I2C/OLED/串口加互斥锁，也不会出现多任务同时刷屏。
 */

static uint8_t s_MaxOk = 0;
static uint8_t s_DsOk = 0;
static uint8_t s_UiStarted = 0;

/*------------------------- 看门狗 / 任务心跳 -------------------------*/

static volatile uint32_t s_Heartbeat[APP_HB_COUNT];

static void App_TaskHeartbeat(uint8_t Id)
{
	if (Id < APP_HB_COUNT)
	{
		s_Heartbeat[Id]++;
	}
}

static void Watchdog_Start(void)
{
#if (APP_USE_IWDG != 0)
	/* 调试器暂停内核时冻结 IWDG，避免断点期间被复位 */
	DBGMCU_Config(DBGMCU_IWDG_STOP, ENABLE);

	IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
	IWDG_SetPrescaler(IWDG_Prescaler_64);
	IWDG_SetReload(APP_IWDG_RELOAD);
	IWDG_ReloadCounter();
	IWDG_Enable();
#endif
}

/*
 * Monitor 任务每 100ms 调用一次：
 * 只有 5 个任务的心跳都在 3.5s 内更新过才喂狗。
 * 任一任务卡死 -> 停止喂狗 -> IWDG 约 4s 后复位整机。
 */
static void Watchdog_Supervise(void)
{
#if (APP_USE_IWDG != 0)
	static uint32_t Last[APP_HB_COUNT];
	static TickType_t LastChange[APP_HB_COUNT];
	TickType_t Now = xTaskGetTickCount();
	uint8_t i;
	uint8_t AllOk = 1;

	for (i = 0; i < APP_HB_COUNT; i++)
	{
		if (s_Heartbeat[i] != Last[i])
		{
			Last[i] = s_Heartbeat[i];
			LastChange[i] = Now;
		}
		if ((Now - LastChange[i]) > pdMS_TO_TICKS(APP_WD_TASK_TIMEOUT_MS))
		{
			AllOk = 0;
		}
	}

	if (AllOk)
	{
		IWDG_ReloadCounter();
	}
#endif
}

/*------------------------- 显示辅助 -------------------------*/

/*
 * 启动诊断标记：直接写在第 4 行末尾并整屏刷新。
 * 如果系统在进入某个任务后卡死，屏幕上会留下该任务的字母，
 * 从而看出停在 Sensor/Temp/Monitor/Display 哪一步。
 * 显示任务接管屏幕后 s_UiStarted=1，后续任务不再标记。
 */
static void Boot_Mark(uint8_t Column, char Mark)
{
#if (APP_BOOT_TRACE != 0)
	if (s_UiStarted) { return; }
	OLED_ShowChar(4, Column, Mark);
	OLED_Refresh();
#else
	(void)Column;
	(void)Mark;
	(void)s_UiStarted;
#endif
}

/* 写满一整行（不足 16 列补空格），用于状态行，避免清屏造成整页重刷 */
static void Display_FixedLine(uint8_t Line, const char *Text)
{
	uint8_t Column = 1;

	while (*Text != '\0' && Column <= 16)
	{
		OLED_ShowChar(Line, Column, *Text);
		Column++;
		Text++;
	}
	while (Column <= 16)
	{
		OLED_ShowChar(Line, Column, ' ');
		Column++;
	}
}

static void Display_Status(const Vitals_t *V)
{
	if (!V->MaxOk)         { Display_FixedLine(1, "MAX30102 ERR"); }
	else if (!V->Finger)   { Display_FixedLine(1, "NO FINGER"); }
	else if (V->Measuring) { Display_FixedLine(1, "Measuring..."); }
	else                   { Display_FixedLine(1, "MAX30102 OK"); }
}

static void Display_HR(const Vitals_t *V)
{
	OLED_ShowString(2, 1, "HR:");
	if (V->HRValid)
	{
		OLED_ShowNumPad(2, 4, V->HR, 3, ' ');
	}
	else
	{
		OLED_ShowString(2, 4, "---");
	}
	OLED_ShowString(2, 7, " bpm");
}

static void Display_SpO2(const Vitals_t *V)
{
	OLED_ShowString(3, 1, "SpO2:");
	if (V->SpO2Valid)
	{
		OLED_ShowNumPad(3, 6, V->SpO2, 3, ' ');
	}
	else
	{
		OLED_ShowString(3, 6, "---");
	}
	OLED_ShowString(3, 9, " %");
}

static void Display_Temp(const Vitals_t *V)
{
	int16_t TempX10;
	uint16_t Abs;
	char Sign = ' ';

	OLED_ShowString(4, 1, "T:");

	if (!V->TempValid)
	{
		OLED_ShowString(4, 3, " --.-");
	}
	else
	{
		TempX10 = V->TempX10;
		if (TempX10 < 0)
		{
			Sign = '-';
			Abs = (uint16_t)(-(int32_t)TempX10);
		}
		else
		{
			Abs = (uint16_t)TempX10;
		}

		if ((Abs / 10u) >= 100u)
		{
			/* 100.0°C 以上：符号位让给百位，保持 "T:100.0 C" 对齐 */
			OLED_ShowNumPad(4, 3, Abs / 10u, 3, ' ');
		}
		else
		{
			OLED_ShowChar(4, 3, Sign);
			OLED_ShowNumPad(4, 4, Abs / 10u, 2, ' ');
		}
		OLED_ShowChar(4, 6, '.');
		OLED_ShowChar(4, 7, (char)('0' + (Abs % 10u)));
	}

	OLED_ShowString(4, 8, " C");

	if (!V->DsOk)
	{
		OLED_ShowString(4, 11, "ERR");
	}
	else if ((V->Alarm & VITAL_ALARM_TEMP) != 0)
	{
		OLED_ShowString(4, 11, "ALM");
	}
	else
	{
		OLED_ShowString(4, 11, "   ");
	}
}

/*------------------------- 任务 -------------------------*/

static void Task_Sensor(void *Param)
{
	MAX30102_Vitals_t V;
	uint32_t Red[MAX30102_FIFO_DEPTH];
	uint32_t Ir[MAX30102_FIFO_DEPTH];
	int16_t Available, Count, i;
	uint8_t FailCount = 0;
	uint8_t ZeroCount = 0;
	TickType_t Last = xTaskGetTickCount();

	(void)Param;
	Boot_Mark(12, 'S');
	memset(&V, 0, sizeof(V));

	for (;;)
	{
		App_TaskHeartbeat(APP_HB_SENSOR);

		/* 不在线：每 2s 试一次，插上后无需复位整机 */
		if (!s_MaxOk)
		{
			MyI2C_Recover();
			if (MAX30102_Init())
			{
				s_MaxOk = 1;
				FailCount = 0;
				memset(&V, 0, sizeof(V));
				Vitals_SetMax(&V);
			}
			else
			{
				Vitals_SetMaxLost();
				vTaskDelay(pdMS_TO_TICKS(APP_SENSOR_RETRY_MS));
				Last = xTaskGetTickCount();
				continue;
			}
		}

		Available = MAX30102_FIFO_Available();

		/* FIFO 溢出说明中间丢了样本，RR 间期已经不可信，重新开始测量 */
		if (Available >= 0 && MAX30102_TakeOverflow())
		{
			MAX30102_AlgorithmReset();
			memset(&V, 0, sizeof(V));
			Vitals_SetMax(&V);
		}

		if (Available < 0)
		{
			ZeroCount = 0;
			FailCount++;
			if (FailCount >= APP_SENSOR_FAIL_LIMIT)
			{
				s_MaxOk = 0;
				FailCount = 0;
				Vitals_SetMaxLost();
			}
		}
		else if (Available == 0)
		{
			/* FIFO 连续 2s 没有新样本：芯片可能自己复位了，重新初始化 */
			FailCount = 0;
			ZeroCount++;
			if (ZeroCount >= 40)
			{
				s_MaxOk = 0;
				ZeroCount = 0;
				Vitals_SetMaxLost();
			}
		}
		else
		{
			FailCount = 0;
			ZeroCount = 0;

			Count = MAX30102_FIFO_Read(Red, Ir, (uint8_t)Available);

			if (Count > 0)
			{
				for (i = 0; i < Count; i++)
				{
					MAX30102_Process(Red[i], Ir[i], &V);
				}
				Vitals_SetMax(&V);
			}
			else if (Count < 0)
			{
				FailCount = 1;
			}
		}

		vTaskDelayUntil(&Last, pdMS_TO_TICKS(APP_SENSOR_PERIOD_MS));
	}
}

static void Task_Temp(void *Param)
{
	int16_t TempX10 = 0;
	TickType_t Last = xTaskGetTickCount();

	(void)Param;
	Boot_Mark(13, 'T');

	for (;;)
	{
		App_TaskHeartbeat(APP_HB_TEMP);

		/* 器件不在线：每 2s 重新探测一次 */
		if (!s_DsOk)
		{
			if (DS18B20_Reset() == 0)
			{
				s_DsOk = 1;
			}
			else
			{
				Vitals_SetTemp(0, 0, 0);
				vTaskDelay(pdMS_TO_TICKS(APP_DS_RETRY_MS));
				Last = xTaskGetTickCount();
				continue;
			}
		}

		if (!DS18B20_TempConvert())
		{
			s_DsOk = 0;
			Vitals_SetTemp(0, 0, 0);
			vTaskDelay(pdMS_TO_TICKS(APP_DS_RETRY_MS));
			Last = xTaskGetTickCount();
			continue;
		}

		/* 12 位精度需要 750ms，留 50ms 余量 */
		vTaskDelay(pdMS_TO_TICKS(APP_TEMP_CONVERSION_MS));

		if (DS18B20_ReadTemp(&TempX10))
		{
			Vitals_SetTemp(TempX10, 1, 1);
		}
		else
		{
			/* 有器件但 CRC 错/读数失败：标记无效，下一轮重试 */
			Vitals_SetTemp(0, 0, 1);
		}

		vTaskDelayUntil(&Last, pdMS_TO_TICKS(APP_TEMP_PERIOD_MS));
	}
}

static void Task_Monitor(void *Param)
{
	Vitals_t V;
	uint8_t Alarm = 0;
	uint8_t NewAlarm;
	TickType_t SpO2LowSince = 0;
	TickType_t Last = xTaskGetTickCount();

	(void)Param;
	Boot_Mark(14, 'M');

	for (;;)
	{
		App_TaskHeartbeat(APP_HB_MONITOR);
		Watchdog_Supervise();

		Vitals_Get(&V);
		NewAlarm = Alarm;

		/* 体温报警：38.0°C 触发，37.5°C 解除，避免在阈值附近反复响 */
		if (V.TempValid && V.TempX10 >= APP_TEMP_ALARM_ON_X10)
		{
			NewAlarm |= VITAL_ALARM_TEMP;
		}
		else if (!V.TempValid || V.TempX10 <= APP_TEMP_ALARM_OFF_X10)
		{
			NewAlarm &= (uint8_t)~VITAL_ALARM_TEMP;
		}

#if (APP_SPO2_ALARM_ENABLE != 0)
		/* 血氧报警：连续 3s 低于 90% 才触发，回到 92% 以上解除 */
		if (V.Finger && V.SpO2Valid && V.SpO2 < APP_SPO2_ALARM_ON)
		{
			if (SpO2LowSince == 0)
			{
				SpO2LowSince = xTaskGetTickCount();
			}
			if ((xTaskGetTickCount() - SpO2LowSince) >=
			    pdMS_TO_TICKS(APP_SPO2_ALARM_HOLD_MS))
			{
				NewAlarm |= VITAL_ALARM_SPO2;
			}
		}
		else
		{
			SpO2LowSince = 0;
			if (!V.SpO2Valid || V.SpO2 >= APP_SPO2_ALARM_OFF)
			{
				NewAlarm &= (uint8_t)~VITAL_ALARM_SPO2;
			}
		}
#endif

#if (APP_HR_ALARM_ENABLE != 0)
		if (V.HRValid && (V.HR < APP_HR_ALARM_LOW || V.HR > APP_HR_ALARM_HIGH))
		{
			NewAlarm |= VITAL_ALARM_HR;
		}
		else if (!V.HRValid || (V.HR >= APP_HR_ALARM_LOW && V.HR <= APP_HR_ALARM_HIGH))
		{
			NewAlarm &= (uint8_t)~VITAL_ALARM_HR;
		}
#endif

		if (NewAlarm != Alarm)
		{
			Alarm = NewAlarm;
			Vitals_SetAlarm(Alarm);
		}

		/* 高温：持续鸣叫；血氧偏低：100ms 响 / 900ms 停 */
		if ((Alarm & VITAL_ALARM_TEMP) != 0)
		{
			Buzzer_ON();
		}
		else if ((Alarm & (VITAL_ALARM_SPO2 | VITAL_ALARM_HR)) != 0)
		{
			TickType_t Now = xTaskGetTickCount();
			Buzzer_Set((uint8_t)((Now % 1000u) < 100u));
		}
		else
		{
			Buzzer_OFF();
		}

		vTaskDelayUntil(&Last, pdMS_TO_TICKS(APP_MONITOR_PERIOD_MS));
	}
}

static void Task_Display(void *Param)
{
	Vitals_t V;
	TickType_t Last = xTaskGetTickCount();
	uint8_t FirstFrame = 1;

	(void)Param;

	Boot_Mark(15, 'D');
	s_UiStarted = 1;

	for (;;)
	{
		App_TaskHeartbeat(APP_HB_DISPLAY);
		Vitals_Get(&V);

		if (FirstFrame)
		{
			/* 第一帧由显示任务自己清掉自检画面和启动标记 */
			OLED_Clear();
			FirstFrame = 0;
		}

		Display_Status(&V);
		Display_HR(&V);
		Display_SpO2(&V);
		Display_Temp(&V);

		/*
		 * 每帧整屏刷新。5Hz 下整屏 1KB 的软件 I2C 只需几毫秒，
		 * 比只刷脏页更可靠，避免脏页标记异常时整屏不更新。
		 */
		OLED_Refresh();

		vTaskDelayUntil(&Last, pdMS_TO_TICKS(APP_DISPLAY_PERIOD_MS));
	}
}

static void Task_Comm(void *Param)
{
	Vitals_t V;
	TickType_t Last = xTaskGetTickCount();

	(void)Param;
	Boot_Mark(16, 'C');

	for (;;)
	{
		App_TaskHeartbeat(APP_HB_COMM);
		Vitals_Get(&V);

		HC05_Report(V.TempX10, V.HR, V.SpO2, V.Finger, V.Alarm);

		vTaskDelayUntil(&Last, pdMS_TO_TICKS(APP_COMM_PERIOD_MS));
	}
}

/*------------------------- 初始化 -------------------------*/

static void App_CreateTask(TaskFunction_t Task, const char *Name,
                           uint16_t StackWords, UBaseType_t Priority)
{
	if (xTaskCreate(Task, Name, StackWords, NULL, Priority, NULL) != pdPASS)
	{
		/* 堆不够或参数非法：停在开机画面，方便定位 */
		Buzzer_OFF();
		Display_FixedLine(4, "TASK CREATE ERR");
		OLED_Refresh();
		for (;;)
		{
		}
	}
}

void App_Init(void)
{
	Vitals_Init();

	Buzzer_Init();

	/* MAX30102：I2C 在 PB7/PB8 */
	MyI2C_Init();
	s_MaxOk = MAX30102_Init();
	Vitals_SetMaxOk(s_MaxOk);

	/* DS18B20：PA3 */
	DS18B20_Init();
	s_DsOk = (uint8_t)((DS18B20_Reset() == 0) ? 1 : 0);
	Vitals_SetTemp(0, 0, s_DsOk);

	/* HC-05：USART1 9600 */
	HC05_Init();

	/* 开机自检画面 */
	OLED_Clear();
	Display_FixedLine(1, "Oximeter v1.1");
	Display_FixedLine(2, s_MaxOk ? "MAX30102 OK" : "MAX30102 ERR");
	Display_FixedLine(3, s_DsOk ? "DS18B20 OK" : "DS18B20 ERR");
	Display_FixedLine(4, "Starting...");
	OLED_Refresh();

	Delay_ms(APP_BOOT_DELAY_MS);

	/* 注意：这里不再清屏。自检画面和启动标记保留到显示任务第一帧，
	 * 如果任务卡死，屏幕上还能看到停在哪个阶段，不会变成纯黑。 */

	/* 显示任务先建，保证后面任何任务出错时都有界面 */
	App_CreateTask(Task_Display, "Display", APP_STACK_DISPLAY, APP_PRIO_DISPLAY);
	App_CreateTask(Task_Sensor,  "Sensor",  APP_STACK_SENSOR,  APP_PRIO_SENSOR);
	App_CreateTask(Task_Temp,    "Temp",    APP_STACK_TEMP,    APP_PRIO_TEMP);
	App_CreateTask(Task_Monitor, "Monitor", APP_STACK_MONITOR, APP_PRIO_MONITOR);
	App_CreateTask(Task_Comm,    "Comm",    APP_STACK_COMM,    APP_PRIO_COMM);

	/* 任务都建好后再开狗，避免创建失败时被反复复位 */
	Watchdog_Start();
}
