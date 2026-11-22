#ifndef __DS18B20_H
#define __DS18B20_H

void DS18B20_Init(void);
uint8_t DS18B20_Reset(void);
void DS18B20_TempConvert(void);
uint8_t DS18B20_ReadTemp(int16_t *Temp);


#endif
