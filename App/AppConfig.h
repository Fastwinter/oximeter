#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/*
 * 应用层可调参数集中在这里，改周期/优先级/栈/报警阈值只需要动这一个文件。
 * 栈的单位是“字”（4 字节），和 xTaskCreate 的参数一致。
 */

/*---------------- 任务周期 ----------------*/
#define APP_SENSOR_PERIOD_MS        50      /* 每 50ms 取一次 FIFO（100sps -> 5 点） */
#define APP_TEMP_PERIOD_MS          1000    /* 体温 1s 更新一次 */
#define APP_DISPLAY_PERIOD_MS       200     /* 界面 5Hz 刷新 */
#define APP_COMM_PERIOD_MS          1000    /* 蓝牙 1s 上报一次 */
#define APP_MONITOR_PERIOD_MS       100     /* 报警/蜂鸣器 10Hz 检查 */

#define APP_TEMP_CONVERSION_MS      800     /* DS18B20 12 位转换需要 750ms */
#define APP_SENSOR_RETRY_MS         2000    /* 传感器不在线时的重试间隔 */
#define APP_DS_RETRY_MS             2000
#define APP_SENSOR_FAIL_LIMIT       5       /* 连续 5 次 I2C 失败判定掉线 */
#define APP_BOOT_DELAY_MS           600     /* 开机自检画面停留时间 */

/* 启动诊断：每个任务启动时在 OLED 第 4 行留一个字母标记
 * S=Sensor T=Temp M=Monitor D=Display C=Comm。排查启动卡死时设为 1。 */
#define APP_BOOT_TRACE              0

/*---------------- 任务优先级（数值越大越高） ----------------*/
#define APP_PRIO_SENSOR             4
#define APP_PRIO_TEMP               3
#define APP_PRIO_MONITOR            2
#define APP_PRIO_DISPLAY            1
#define APP_PRIO_COMM               1

/*---------------- 任务栈（单位：字） ----------------*/
#define APP_STACK_SENSOR            384     /* 1.5KB：FIFO 缓冲 + 浮点算法 */
#define APP_STACK_TEMP              256
#define APP_STACK_MONITOR           160
#define APP_STACK_DISPLAY           256
#define APP_STACK_COMM              320

/*---------------- 看门狗 ----------------*/
/*
 * IWDG 约 4s 超时（LSI 40kHz / 64 分频 * 2500）。
 * Monitor 任务只有在 5 个任务心跳都新鲜时才喂狗；任一任务卡死 3.5s
 * 就停止喂狗，约 4s 后硬件复位。
 * 调试时如果不想被复位，可把 APP_USE_IWDG 设为 0；正常调试停下时
 * DBGMCU 会冻结 IWDG，不会因为断点而复位。
 */
#define APP_USE_IWDG                1
#define APP_WD_TASK_TIMEOUT_MS      3500
#define APP_IWDG_RELOAD             2500

/* 任务心跳编号，顺序要和 App.c 里数组一致 */
#define APP_HB_SENSOR               0
#define APP_HB_TEMP                 1
#define APP_HB_MONITOR              2
#define APP_HB_DISPLAY              3
#define APP_HB_COMM                 4
#define APP_HB_COUNT                5

/*---------------- 报警阈值 ----------------*/
#define APP_TEMP_ALARM_ON_X10       380     /* 38.0°C 触发 */
#define APP_TEMP_ALARM_OFF_X10      375     /* 37.5°C 解除（0.5°C 滞回） */

#define APP_SPO2_ALARM_ENABLE       1
#define APP_SPO2_ALARM_ON           90      /* 低于 90% 触发 */
#define APP_SPO2_ALARM_OFF          92      /* 回到 92% 以上解除 */
#define APP_SPO2_ALARM_HOLD_MS      3000    /* 连续 3s 才报警，滤掉瞬时抖动 */

#define APP_HR_ALARM_ENABLE         0       /* 默认不按心率报警 */
#define APP_HR_ALARM_LOW            50
#define APP_HR_ALARM_HIGH           120

#endif
