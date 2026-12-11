#ifndef APP_H
#define APP_H

/* 初始化板级外设、做开机自检、创建所有应用任务。调用后由 main 启动调度器。 */
void App_Init(void);

#endif
