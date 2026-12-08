#include "uart.h"
#include <avr/io.h>
#include <avr/interrupt.h>
#include <stddef.h>
#include <util/atomic.h>
#include "FreeRTOS.h"
#include "task.h"

#define RX_BUFFER_SIZE 32U

static volatile char rxBuffer[RX_BUFFER_SIZE];
static volatile uint8_t rxHead = 0; /* next write position */
static volatile uint8_t rxTail = 0; /* next read position */
static volatile uint16 g_rxOverflowCount = 0;

/* Cooperative TX ownership flag; avoids allocating another RTOS object. */
static volatile uint8_t g_txBusy = 0;

void UART_init(uint32_t baudrate, uint32_t f_cpu)
{
    uint16 ubrr = (uint16)((f_cpu / (16UL * baudrate)) - 1UL);

    UBRRH = (uint8_t)(ubrr >> 8);
    UBRRL = (uint8_t)ubrr;

    /* Enable receiver, transmitter, and RX-complete interrupt. */
    UCSRB = (1 << RXEN) | (1 << TXEN) | (1 << RXCIE);
    UCSRC = (1 << URSEL) | (1 << UCSZ1) | (1 << UCSZ0);
}

/* Captures each received byte into the ring buffer. */
ISR(USART_RXC_vect)
{
    char c = UDR; /* Read UDR to clear the receive interrupt condition. */
    uint8_t nextHead = (uint8_t)((rxHead + 1U) % RX_BUFFER_SIZE);

    if (nextHead != rxTail) {
        rxBuffer[rxHead] = c;
        rxHead = nextHead;
    } else if (g_rxOverflowCount != 0xFFFFU) {
        /* Saturate rather than allowing the diagnostic counter to wrap. */
        g_rxOverflowCount++;
    }
}

void UART_TransmitChar(char c)
{
    while (!(UCSRA & (1 << UDRE))) {
        /* Wait until the UART data register is ready. */
    }
    UDR = c;
}

void UART_Println(const char *str)
{
    uint8_t acquired = 0;

    if (str == NULL) {
        return;
    }

    /*
     * Serialize task-level messages without holding interrupts disabled
     * during the relatively slow UART transmission.
     */
    while (!acquired) {
        taskENTER_CRITICAL();
        if (!g_txBusy) {
            g_txBusy = 1;
            acquired = 1;
        }
        taskEXIT_CRITICAL();

        if (!acquired) {
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }

    while (*str) {
        UART_TransmitChar(*str++);
    }

    UART_TransmitChar('\r');
    UART_TransmitChar('\n');

    taskENTER_CRITICAL();
    g_txBusy = 0;
    taskEXIT_CRITICAL();
}

char UART_ReceiveChar(void)
{
    while (rxHead == rxTail) {
        /* Caller normally checks UART_Available() before calling. */
    }

    char c = rxBuffer[rxTail];
    rxTail = (uint8_t)((rxTail + 1U) % RX_BUFFER_SIZE);
    return c;
}

uint8_t UART_Available(void)
{
    return (rxHead != rxTail) ? 1U : 0U;
}

uint16 UART_GetRxOverflowCount(void)
{
    uint16 count;

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        count = g_rxOverflowCount;
    }

    return count;
}
