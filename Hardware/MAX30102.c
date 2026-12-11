#include "stm32f10x.h"
#include "MAX30102.h"
#include "MyI2C.h"
#include "Delay.h"
#include "string.h"

static uint8_t MAX30102_ReadRegs(uint8_t Address, uint8_t *Data, uint8_t Length);

/* FIFO 溢出标志：FIFO_Available 读 OVF_COUNTER 时顺便记录，读后由上层取走 */
static uint8_t s_FifoOverflow = 0;

/* 手指在位期间的一次性初始化状态，不随算法复位（溢出/伪峰）清零：
 * 只有手指真正移开或传感器重新初始化时才重新进入 Measuring。 */
static uint8_t s_MeasReady = 0;
static uint16_t s_FingerSamples = 0;

/*----------------------------- I2C 基础读写 -----------------------------*/

uint8_t MAX30102_Write(uint8_t Address, uint8_t Data)
{
	MyI2C_Start();
	MyI2C_SendByte(MAX30102_ADDR_W);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return 0; }

	MyI2C_SendByte(Address);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return 0; }

	MyI2C_SendByte(Data);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return 0; }

	MyI2C_Stop();
	return 1;
}

uint8_t MAX30102_Read(uint8_t Address, uint8_t *Data)
{
	return MAX30102_ReadRegs(Address, Data, 1);
}

/*
 * 连续读多个寄存器（地址自增）。
 * MAX30102 的 FIFO 和数据寄存器都支持一次事务连续读，
 * 用来把「一次读 5~32 个样本」压缩成一次 I2C 传输。
 */
static uint8_t MAX30102_ReadRegs(uint8_t Address, uint8_t *Data, uint8_t Length)
{
	uint8_t i;

	if (Data == 0 || Length == 0) { return 0; }

	MyI2C_Start();
	MyI2C_SendByte(MAX30102_ADDR_W);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return 0; }

	MyI2C_SendByte(Address);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return 0; }

	MyI2C_Start();
	MyI2C_SendByte(MAX30102_ADDR_R);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return 0; }

	for (i = 0; i < Length; i++)
	{
		Data[i] = MyI2C_ReceiveByte();
		MyI2C_SendAck((i == (uint8_t)(Length - 1)) ? 1 : 0);
	}
	MyI2C_Stop();

	return 1;
}

uint8_t MAX30102_ReadID(void)
{
	uint8_t Id = 0;

	if (!MAX30102_Read(MAX30102_REG_PART_ID, &Id)) { return 0; }
	return Id;
}

/*----------------------------- 初始化 -----------------------------*/

uint8_t MAX30102_Init(void)
{
	uint8_t Id = 0;
	uint8_t Mode = 0;
	uint8_t i;

	/* 1. 先确认芯片在位，ID 必须是 0x15 */
	if (!MAX30102_Read(MAX30102_REG_PART_ID, &Id)) { return 0; }
	if (Id != MAX30102_PART_ID_VALUE) { return 0; }

	/* 2. 软复位，并等待复位位自动清零 */
	if (!MAX30102_Write(MAX30102_REG_MODE_CONFIG, MAX30102_MODE_RESET)) { return 0; }
	for (i = 0; i < 50; i++)
	{
		Delay_ms(2);
		if (MAX30102_Read(MAX30102_REG_MODE_CONFIG, &Mode) && (Mode & 0x40) == 0)
		{
			break;
		}
	}
	if (i >= 50) { return 0; }

	/* 3. 清 FIFO 指针，丢弃复位前残留的数据 */
	if (!MAX30102_Write(MAX30102_REG_FIFO_WR_PTR, 0x00)) { return 0; }
	if (!MAX30102_Write(MAX30102_REG_OVF_COUNTER, 0x00)) { return 0; }
	if (!MAX30102_Write(MAX30102_REG_FIFO_RD_PTR, 0x00)) { return 0; }

	/* 4. FIFO / SpO2 / LED 电流配置 */
	if (!MAX30102_Write(MAX30102_REG_FIFO_CONFIG, MAX30102_FIFO_CONFIG_VAL)) { return 0; }
	if (!MAX30102_Write(MAX30102_REG_SPO2_CONFIG, MAX30102_SPO2_CONFIG_VAL)) { return 0; }
	if (!MAX30102_Write(MAX30102_REG_LED_RED, MAX30102_RED_LED_VAL)) { return 0; }
	if (!MAX30102_Write(MAX30102_REG_LED_IR, MAX30102_IR_LED_VAL)) { return 0; }

	/* 5. 进入 SpO2 模式，并回读确认 */
	if (!MAX30102_Write(MAX30102_REG_MODE_CONFIG, MAX30102_MODE_SPO2)) { return 0; }
	if (!MAX30102_Read(MAX30102_REG_MODE_CONFIG, &Mode)) { return 0; }
	if ((Mode & 0x07) != MAX30102_MODE_SPO2) { return 0; }

	s_FifoOverflow = 0;
	s_MeasReady = 0;
	s_FingerSamples = 0;
	MAX30102_AlgorithmReset();
	return 1;
}

/*----------------------------- FIFO 读取 -----------------------------*/

/*
 * 返回 FIFO 中待读样本数（0~32），I2C 出错返回 -1。
 * 注意：读 OVF_COUNTER 有清零副作用，这里正好用来清除溢出标志。
 */
int16_t MAX30102_FIFO_Available(void)
{
	uint8_t Reg[3];
	uint8_t Count;

	if (!MAX30102_ReadRegs(MAX30102_REG_FIFO_WR_PTR, Reg, 3)) { return -1; }

	s_FifoOverflow = (Reg[1] != 0) ? 1 : 0;

	Count = (uint8_t)((Reg[0] - Reg[2]) & 0x1F);

	/* 写指针和读指针正好相等但发生过溢出：说明整整写满了一圈 */
	if (Count == 0 && Reg[1] != 0)
	{
		Count = MAX30102_FIFO_DEPTH;
	}

	return (int16_t)Count;
}

uint8_t MAX30102_TakeOverflow(void)
{
	uint8_t Flag = s_FifoOverflow;
	s_FifoOverflow = 0;
	return Flag;
}

/*
 * 一次突发读出 MaxSamples 个样本（每个样本 6 字节：RED 3 字节 + IR 3 字节）。
 * 返回实际读到的样本数，I2C 出错返回 -1。
 */
int16_t MAX30102_FIFO_Read(uint32_t *Red, uint32_t *Ir, uint8_t MaxSamples)
{
	uint16_t i, Total;
	uint8_t Byte;
	uint8_t Sample = 0;
	uint32_t RedValue = 0;
	uint32_t IrValue = 0;

	if (Red == 0 || Ir == 0 || MaxSamples == 0) { return 0; }
	if (MaxSamples > MAX30102_FIFO_DEPTH) { MaxSamples = MAX30102_FIFO_DEPTH; }

	Total = (uint16_t)MaxSamples * 6u;

	MyI2C_Start();
	MyI2C_SendByte(MAX30102_ADDR_W);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return -1; }

	MyI2C_SendByte(MAX30102_REG_FIFO_DATA);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return -1; }

	MyI2C_Start();
	MyI2C_SendByte(MAX30102_ADDR_R);
	if (MyI2C_ReceiveAck()) { MyI2C_Stop(); return -1; }

	for (i = 0; i < Total; i++)
	{
		Byte = MyI2C_ReceiveByte();
		MyI2C_SendAck((i == (uint16_t)(Total - 1u)) ? 1 : 0);

		switch (i % 6u)
		{
		case 0:
			RedValue = (uint32_t)Byte << 10;
			break;
		case 1:
			RedValue |= (uint32_t)Byte << 2;
			break;
		case 2:
			RedValue |= (uint32_t)(Byte >> 6);
			Red[Sample] = RedValue;
			break;
		case 3:
			IrValue = (uint32_t)Byte << 10;
			break;
		case 4:
			IrValue |= (uint32_t)Byte << 2;
			break;
		default:
			IrValue |= (uint32_t)(Byte >> 6);
			Ir[Sample] = IrValue;
			Sample++;
			break;
		}
	}

	MyI2C_Stop();
	return (int16_t)Sample;
}

/*----------------------------- 心率 / 血氧算法 -----------------------------*/

/*
 * 算法状态集中在一个结构体里，而不是散落的全局变量。
 * 手指移开、传感器重新初始化时整体清零，不会把上一次的数据带进来。
 */
typedef struct
{
	float Ir_DC;                              /* 红外直流分量 */
	float Red_DC;                             /* 红光直流分量 */
	int32_t Ir_AC[MAX30102_AC_WINDOW];        /* 红外交流滑动窗口 */
	int32_t Red_AC[MAX30102_AC_WINDOW];       /* 红光交流滑动窗口 */
	uint16_t AC_Index;
	uint16_t AC_Count;                        /* 已填样本数，最多到窗口长度 */
	int32_t Ir_Prev1;
	int32_t Ir_Prev2;
	uint16_t BeatCounter;                     /* 距上一个心跳的样本数 */
	uint16_t RR[MAX30102_RR_AVG];
	uint16_t RR_Sum;
	uint8_t RR_Index;
	uint8_t RR_Count;
	uint16_t Beats;
	uint8_t HR;
	uint8_t BeatSeen;
	uint8_t Finger;
	uint8_t BPMHistory[3];                    /* 最近 3 次 BPM，用于中值滤波 */
	uint8_t BPMCount;
	uint8_t BPMIndex;
	uint8_t RejectCount;                      /* 连续被剔除的伪峰数 */
	uint16_t SpO2BadCount;                    /* 连续没有有效血氧的样本数 */
	float Ratio;
	float SpO2;
} MAX30102_Alg_t;

static MAX30102_Alg_t s_Alg;

void MAX30102_AlgorithmReset(void)
{
	memset(&s_Alg, 0, sizeof(s_Alg));
}

/* 只清节拍相关状态，保留直流分量（用于 8s 无心跳后的超时复位） */
static void MAX30102_ResetBeat(void)
{
	uint8_t i;

	s_Alg.HR = 0;
	s_Alg.BeatSeen = 0;
	s_Alg.BeatCounter = 0;
	s_Alg.RR_Sum = 0;
	s_Alg.RR_Index = 0;
	s_Alg.RR_Count = 0;
	s_Alg.RejectCount = 0;
	s_Alg.BPMCount = 0;
	s_Alg.BPMIndex = 0;
	s_Alg.BPMHistory[0] = 0;
	s_Alg.BPMHistory[1] = 0;
	s_Alg.BPMHistory[2] = 0;
	for (i = 0; i < MAX30102_RR_AVG; i++)
	{
		s_Alg.RR[i] = 0;
	}
}

/* 三个 BPM 取中值，抑制单次伪峰 */
static uint8_t MAX30102_Median3(uint8_t A, uint8_t B, uint8_t C)
{
	if ((A <= B && B <= C) || (C <= B && B <= A)) { return B; }
	if ((B <= A && A <= C) || (C <= A && A <= B)) { return A; }
	return C;
}

void MAX30102_Process(uint32_t Red, uint32_t Ir, MAX30102_Vitals_t *Out)
{
	float Ir_PP, Red_PP, Ir_Thr, R_Now, SpO2;
	int32_t Ir_Pulse, Red_Pulse, Ir_Max, Ir_Min, Red_Max, Red_Min;
	uint16_t i, RR, BPM, AvgRR;
	uint8_t Finger;
	uint8_t AcceptBeat;
	uint8_t BeatReset;
	uint8_t Spo2Updated;

	if (Out == 0) { return; }

	BeatReset = 0;
	Spo2Updated = 0;

	/* 1. 直流跟踪：低通滤掉交流，得到每个通道的基线 */
	if (s_Alg.Ir_DC < 1.0f) { s_Alg.Ir_DC = (float)Ir; }
	s_Alg.Ir_DC = (1.0f - MAX30102_DC_ALPHA) * s_Alg.Ir_DC + MAX30102_DC_ALPHA * (float)Ir;

	if (s_Alg.Red_DC < 1.0f) { s_Alg.Red_DC = (float)Red; }
	s_Alg.Red_DC = (1.0f - MAX30102_DC_ALPHA) * s_Alg.Red_DC + MAX30102_DC_ALPHA * (float)Red;

	/* 2. 交流分量：脉搏到来时透过光减少，所以用「直流 - 瞬时值」 */
	Ir_Pulse  = (int32_t)(s_Alg.Ir_DC - (float)Ir);
	Red_Pulse = (int32_t)((float)Red - s_Alg.Red_DC);

	/* 3. 手指检测：直接看原始值，手指放上/移开都能立刻响应。
	 *    如果用滤波后的直流判断，手指移开时直流要衰减 0.5s 才会掉下去。 */
	Finger = ((float)Ir > MAX30102_FINGER_DC_MIN &&
	          (float)Red > MAX30102_FINGER_DC_MIN) ? 1 : 0;

	if (!Finger)
	{
		/* 手指刚移开：整体清零，界面立刻显示 --，避免残留上一次读数 */
		if (s_Alg.Finger) { MAX30102_AlgorithmReset(); }
		s_Alg.Finger = 0;
		s_MeasReady = 0;
		s_FingerSamples = 0;

		Out->hr = 0;
		Out->spo2 = 0;
		Out->finger = 0;
		Out->hr_valid = 0;
		Out->spo2_valid = 0;
		Out->measuring = 0;
		Out->beats = 0;
		return;
	}

	if (!s_Alg.Finger)
	{
		/* 手指刚放上：清空波形窗口，从这一帧重新积累 */
		MAX30102_AlgorithmReset();
		s_Alg.Ir_DC = (float)Ir;
		s_Alg.Red_DC = (float)Red;
		s_Alg.Finger = 1;
		s_MeasReady = 0;
		s_FingerSamples = 0;

		/* 上面算出的交流分量是用旧直流算的，这里按新直流重算一次 */
		Ir_Pulse  = (int32_t)(s_Alg.Ir_DC - (float)Ir);
		Red_Pulse = (int32_t)((float)Red - s_Alg.Red_DC);
	}

	if (s_FingerSamples < 0xFFFFu) { s_FingerSamples++; }

	/* 4. 填入交流滑动窗口 */
	s_Alg.Ir_AC[s_Alg.AC_Index] = Ir_Pulse;
	s_Alg.Red_AC[s_Alg.AC_Index] = Red_Pulse;
	s_Alg.AC_Index = (uint16_t)((s_Alg.AC_Index + 1u) % MAX30102_AC_WINDOW);
	if (s_Alg.AC_Count < MAX30102_AC_WINDOW) { s_Alg.AC_Count++; }

	/* 5. 窗口填满后才计算，避免用前 1.28s 的无效数据 */
	if (s_Alg.AC_Count >= MAX30102_AC_WINDOW)
	{
		Ir_Max = Ir_Min = s_Alg.Ir_AC[0];
		Red_Max = Red_Min = s_Alg.Red_AC[0];
		for (i = 0; i < MAX30102_AC_WINDOW; i++)
		{
			if (s_Alg.Ir_AC[i] > Ir_Max) { Ir_Max = s_Alg.Ir_AC[i]; }
			if (s_Alg.Ir_AC[i] < Ir_Min) { Ir_Min = s_Alg.Ir_AC[i]; }
			if (s_Alg.Red_AC[i] > Red_Max) { Red_Max = s_Alg.Red_AC[i]; }
			if (s_Alg.Red_AC[i] < Red_Min) { Red_Min = s_Alg.Red_AC[i]; }
		}

		Ir_PP = (float)(Ir_Max - Ir_Min);
		Red_PP = (float)(Red_Max - Red_Min);

		if (Ir_PP >= MAX30102_IR_PP_MIN)
		{
			/* 阈值取峰峰值的 70%，随信号幅度自适应 */
			Ir_Thr = (float)Ir_Min + 0.7f * Ir_PP;

			/* 6. 峰检测：前一个点同时高于前前点和当前点，且过了不应期 */
			if (s_Alg.Ir_Prev1 > s_Alg.Ir_Prev2 &&
			    s_Alg.Ir_Prev1 >= Ir_Pulse &&
			    (float)s_Alg.Ir_Prev1 > Ir_Thr &&
			    s_Alg.BeatCounter > MAX30102_BEAT_REFRACTORY)
			{
				s_Alg.Beats++;

				if (s_Alg.BeatSeen && s_Alg.BeatCounter > 0)
				{
					RR = s_Alg.BeatCounter;
					AcceptBeat = 1;

					/* RR 与最近平均值偏差过大，判为伪峰（运动/抖动） */
					if (s_Alg.RR_Count >= 2 && s_Alg.RR_Sum > 0)
					{
						AvgRR = (uint16_t)(s_Alg.RR_Sum / s_Alg.RR_Count);
						if ((uint32_t)RR * 100u <
						        (uint32_t)AvgRR * (100u - MAX30102_RR_TOLERANCE_PCT) ||
						    (uint32_t)RR * 100u >
						        (uint32_t)AvgRR * (100u + MAX30102_RR_TOLERANCE_PCT))
						{
							AcceptBeat = 0;
						}
					}

					if (AcceptBeat)
					{
						/* 最近 4 个 RR 间隔的滑动平均 */
						s_Alg.RR_Sum -= s_Alg.RR[s_Alg.RR_Index];
						s_Alg.RR[s_Alg.RR_Index] = RR;
						s_Alg.RR_Sum += RR;
						s_Alg.RR_Index = (uint8_t)((s_Alg.RR_Index + 1u) % MAX30102_RR_AVG);
						if (s_Alg.RR_Count < MAX30102_RR_AVG) { s_Alg.RR_Count++; }

						if (s_Alg.RR_Sum > 0)
						{
							/* 60 * 100 / 平均RR；加半个分母做四舍五入 */
							BPM = (uint16_t)((60u * MAX30102_SAMPLE_RATE_HZ * s_Alg.RR_Count +
							                  s_Alg.RR_Sum / 2u) / s_Alg.RR_Sum);
							if (BPM >= MAX30102_HR_MIN && BPM <= MAX30102_HR_MAX)
							{
								/* 最近 3 次 BPM 做中值滤波，抑制单次伪值 */
								s_Alg.BPMHistory[s_Alg.BPMIndex] = (uint8_t)BPM;
								s_Alg.BPMIndex = (uint8_t)((s_Alg.BPMIndex + 1u) % 3u);
								if (s_Alg.BPMCount < 3u) { s_Alg.BPMCount++; }

								if (s_Alg.BPMCount == 1u)
								{
									s_Alg.HR = s_Alg.BPMHistory[0];
								}
								else if (s_Alg.BPMCount == 2u)
								{
									s_Alg.HR = (uint8_t)((s_Alg.BPMHistory[0] +
									                      s_Alg.BPMHistory[1] + 1u) / 2u);
								}
								else
								{
									s_Alg.HR = MAX30102_Median3(s_Alg.BPMHistory[0],
									                            s_Alg.BPMHistory[1],
									                            s_Alg.BPMHistory[2]);
								}
							}
						}
						s_Alg.RejectCount = 0;
					}
					else
					{
						s_Alg.RejectCount++;
						if (s_Alg.RejectCount >= MAX30102_MAX_REJECTS)
						{
							/* 连续伪峰太多：作废本次测量，等信号稳定后重新开始 */
							MAX30102_ResetBeat();
							BeatReset = 1;
						}
					}
				}

				if (!BeatReset)
				{
					s_Alg.BeatSeen = 1;
					s_Alg.BeatCounter = 0;
				}
			}
		}

		/* 7. 血氧：R = (ACred/DCred) / (ACir/DCir) */
		if (s_Alg.Ir_DC > 1000.0f && s_Alg.Red_DC > 1000.0f &&
		    Ir_PP >= MAX30102_IR_PP_MIN && Red_PP >= MAX30102_RED_PP_MIN)
		{
			R_Now = (Red_PP / s_Alg.Red_DC) / (Ir_PP / s_Alg.Ir_DC);

			/* R 的合理范围，超出说明信号不可信，宁可保持上一次值 */
			if (R_Now > 0.4f && R_Now < 3.4f)
			{
				if (s_Alg.Ratio < 0.01f) { s_Alg.Ratio = R_Now; }
				s_Alg.Ratio = 0.98f * s_Alg.Ratio + 0.02f * R_Now;

				SpO2 = -45.060f * s_Alg.Ratio * s_Alg.Ratio +
				        30.354f * s_Alg.Ratio + 94.845f;
				if (SpO2 > 100.0f) { SpO2 = 100.0f; }
				if (SpO2 < 0.0f)   { SpO2 = 0.0f; }
				s_Alg.SpO2 = SpO2;
				s_Alg.SpO2BadCount = 0;
				Spo2Updated = 1;
			}
		}
	}

	/* 7.1 连续一段时间没有有效血氧：作废旧值，界面显示 -- */
	if (!Spo2Updated)
	{
		if (s_Alg.SpO2BadCount < 0xFFFFu) { s_Alg.SpO2BadCount++; }
		if (s_Alg.SpO2BadCount >
		    (uint16_t)(MAX30102_SAMPLE_RATE_HZ * MAX30102_SPO2_BAD_TIMEOUT_S))
		{
			s_Alg.SpO2 = 0.0f;
			s_Alg.Ratio = 0.0f;
		}
	}

	/* 8. 8s 没有新心跳：心率作废，但保留直流跟踪 */
	if (s_Alg.BeatSeen &&
	    s_Alg.BeatCounter > (uint16_t)(MAX30102_SAMPLE_RATE_HZ * MAX30102_BEAT_TIMEOUT_S))
	{
		MAX30102_ResetBeat();
	}

	/* 9. 移位寄存器推进 + 不应期计数 */
	s_Alg.Ir_Prev2 = s_Alg.Ir_Prev1;
	s_Alg.Ir_Prev1 = Ir_Pulse;
	if (s_Alg.BeatCounter < 0xFFFFu) { s_Alg.BeatCounter++; }

	Out->hr = s_Alg.HR;
	Out->spo2 = (uint8_t)(s_Alg.SpO2 + 0.5f);
	Out->finger = 1;
	Out->hr_valid = (s_Alg.HR >= MAX30102_HR_MIN) ? 1 : 0;
	Out->spo2_valid = (s_Alg.SpO2 >= 1.0f) ? 1 : 0;

	/*
	 * Measuring 只在手指刚放上时出现一次：
	 *   - 窗口填满且 HR/SpO2 至少有一个有效，或者
	 *   - 手指在位已满 6s（信号太弱也不无限等待）
	 * 之后只要手指不离开就一直显示实时值（无效显示 ---），
	 * 不再因为中途信号波动重新进入 Measuring。
	 */
	if (!s_MeasReady)
	{
		if ((s_Alg.AC_Count >= MAX30102_AC_WINDOW &&
		     (Out->hr_valid || Out->spo2_valid)) ||
		    s_FingerSamples >= (uint16_t)(MAX30102_SAMPLE_RATE_HZ * 6u))
		{
			s_MeasReady = 1;
		}
	}

	Out->measuring = (uint8_t)((s_MeasReady != 0) ? 0 : 1);
	Out->beats = s_Alg.Beats;
}
