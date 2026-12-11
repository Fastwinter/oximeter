#include "Vitals.h"
#include "FreeRTOS.h"
#include "task.h"
#include "string.h"

static Vitals_t s_Vitals;

void Vitals_Init(void)
{
	taskENTER_CRITICAL();
	memset(&s_Vitals, 0, sizeof(s_Vitals));
	taskEXIT_CRITICAL();
}

void Vitals_Get(Vitals_t *Out)
{
	if (Out == 0) { return; }

	taskENTER_CRITICAL();
	*Out = s_Vitals;
	taskEXIT_CRITICAL();
}

void Vitals_SetMax(const MAX30102_Vitals_t *In)
{
	if (In == 0) { return; }

	taskENTER_CRITICAL();
	s_Vitals.HR = In->hr;
	s_Vitals.SpO2 = In->spo2;
	s_Vitals.Finger = In->finger;
	s_Vitals.Measuring = In->measuring;
	s_Vitals.HRValid = In->hr_valid;
	s_Vitals.SpO2Valid = In->spo2_valid;
	s_Vitals.Beats = In->beats;
	s_Vitals.MaxOk = 1;
	taskEXIT_CRITICAL();
}

void Vitals_SetMaxLost(void)
{
	taskENTER_CRITICAL();
	s_Vitals.HR = 0;
	s_Vitals.SpO2 = 0;
	s_Vitals.Finger = 0;
	s_Vitals.Measuring = 0;
	s_Vitals.HRValid = 0;
	s_Vitals.SpO2Valid = 0;
	s_Vitals.Beats = 0;
	s_Vitals.MaxOk = 0;
	taskEXIT_CRITICAL();
}

void Vitals_SetMaxOk(uint8_t Ok)
{
	taskENTER_CRITICAL();
	s_Vitals.MaxOk = (Ok != 0) ? 1 : 0;
	if (!s_Vitals.MaxOk)
	{
		s_Vitals.HR = 0;
		s_Vitals.SpO2 = 0;
		s_Vitals.Finger = 0;
		s_Vitals.Measuring = 0;
		s_Vitals.HRValid = 0;
		s_Vitals.SpO2Valid = 0;
	}
	taskEXIT_CRITICAL();
}

void Vitals_SetTemp(int16_t TempX10, uint8_t Valid, uint8_t DsOk)
{
	taskENTER_CRITICAL();
	if (Valid)
	{
		s_Vitals.TempX10 = TempX10;
		s_Vitals.TempValid = 1;
	}
	else
	{
		s_Vitals.TempX10 = 0;
		s_Vitals.TempValid = 0;
	}
	s_Vitals.DsOk = (DsOk != 0) ? 1 : 0;
	taskEXIT_CRITICAL();
}

void Vitals_SetAlarm(uint8_t Alarm)
{
	taskENTER_CRITICAL();
	s_Vitals.Alarm = Alarm;
	taskEXIT_CRITICAL();
}
