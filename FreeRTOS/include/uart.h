
#ifndef FREERTOS_INCLUDE_UART_H_
#define FREERTOS_INCLUDE_UART_H_

#include <stdint.h>
#include <avr/pgmspace.h>
#include "std_types.h"

void UART_init(uint32_t baudrate, uint32_t f_cpu);
void UART_TransmitChar(char c);
void UART_Println(const char *str);
void UART_Println_P(PGM_P str);
char UART_ReceiveChar(void);
uint8_t UART_Available(void);

/* Number of bytes discarded because the RX ring buffer was full. */
uint16 UART_GetRxOverflowCount(void);

#endif /* FREERTOS_INCLUDE_UART_H_ */
