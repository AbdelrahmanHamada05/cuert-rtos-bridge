#include <avr/io.h>
#include <avr/pgmspace.h>
#include <stdio.h>
#include <string.h>
#include "std_types.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "FreeRTOSConfig.h"
#include "interface.h"

#ifndef portMAX_DELAY
#define portMAX_DELAY ((TickType_t)0xFFFF)
#endif

QueueHandle_t xCommandQueue = NULL;

#define MAX_BUFFER_SIZE  64

void vCommandRxTask(void *pvParameters);
//void vTestConsumerTask(void *pvParameters);
void vActuateTask(void *pvParameters);
void vWatchdogTask(void *pvParameters);
void vStatusTask(void *pvParameters);

int main(void) {
	UART_init(9600, F_CPU);
	Actuator_init();

	UART_Println_P(PSTR("MCU BOOT OK"));

	xCommandQueue = xQueueCreate(5, sizeof(Command_t));
	if (xCommandQueue == NULL) {
	    UART_Println_P(PSTR("QUEUE CREATE FAILED - OUT OF HEAP"));
	    while(1); // halt here so you know immediately
	}

	BaseType_t xResult;

	xResult = xTaskCreate(vWatchdogTask, "WDT", 120, NULL, 2, NULL);
	if (xResult != pdPASS) {
	    UART_Println_P(PSTR("WDT TASK CREATE FAILED - OUT OF HEAP"));
	    while(1);
	}

	xResult = xTaskCreate(vCommandRxTask, "CMD_RX", 220, NULL, 4, NULL);
	if (xResult != pdPASS) {
	    UART_Println_P(PSTR("CMD_RX TASK CREATE FAILED - OUT OF HEAP"));
	    while(1);
	}

	xResult = xTaskCreate(vActuateTask, "ACTUATE", 150, NULL, 3, NULL);
	if (xResult != pdPASS) {
	    UART_Println_P(PSTR("ACTUATE TASK CREATE FAILED - OUT OF HEAP"));
	    while(1);
	}

	xResult = xTaskCreate(vStatusTask, "STATUS", 250, NULL, 1, NULL);
	if (xResult != pdPASS) {
	    UART_Println_P(PSTR("STATUS TASK CREATE FAILED - OUT OF HEAP"));
	    while(1);
	}


//	xTaskCreate(vTestConsumerTask, "TEST_RX", 200, NULL, 3, NULL);
//	xTaskCreate(vCommandRxTask,    "CMD_RX",  220, NULL, 2, NULL);

	vTaskStartScheduler();

	/* The scheduler returns only when it could not start successfully. */
	UART_Println_P(PSTR("SCHEDULER START FAILED: insufficient RTOS heap"));
	while (1);

}



void vCommandRxTask(void *pvParameters){
	(void)pvParameters;
	char Buffer[MAX_BUFFER_SIZE];
	Command_t cmd;
	char c;
	char extra;
	TickType_t rxTickSnapshot;
	sint32 i = 0;
	int val = 0;
	uint8_t lineOverflow = 0;

	while(1){
		while (!UART_Available()) { vTaskDelay(pdMS_TO_TICKS(1)); }
		c = UART_ReceiveChar();
		if(c == '\r' || c == '\n'){
			if (lineOverflow) {
				UART_Println_P(PSTR("Command rejected: line too long"));
			} else if(i > 0){
				Buffer[i] = '\0';
				uint8 validCommand = 0;
				extra = '\0';

				if(sscanf_P(Buffer, PSTR("THROTTLE %d %c"), &val, &extra) == 1){
					if (val >= 0 && val <= 100) {
						cmd.type = 'T';
						cmd.value = (int16_t)val;
						validCommand = 1;
					}
				}
				else if(sscanf_P(Buffer, PSTR("STEER %d %c"), &val, &extra) == 1){
					if (val >= -100 && val <= 100) {
						cmd.type = 'S';
						cmd.value = (int16_t)val;
						validCommand = 1;
					}
				}
				else if(sscanf_P(Buffer, PSTR("BRAKE %d %c"), &val, &extra) == 1){
					if (val >= 0 && val <= 100) {
						cmd.type = 'B';
						cmd.value = (int16_t)val;
						validCommand = 1;
					}
				}
				else if(strcmp_P(Buffer, PSTR("PING")) == 0){
					cmd.type = 'P';
					cmd.value = 0;
					validCommand = 1;
				}
				if(validCommand){
					/* Preserve command order, including BRAKE 100 followed by BRAKE 0. */
					/*
					 * Capture the epoch immediately before queueing. The tick
					 * snapshot is atomic on the 8-bit AVR.
					 */
					cmd.epoch = Command_GetEpoch();
					taskENTER_CRITICAL();
					rxTickSnapshot = xTaskGetTickCount();
					taskEXIT_CRITICAL();
					cmd.timestamp_ms =
						((uint32_t)rxTickSnapshot * 1000UL) / configTICK_RATE_HZ;

					/*
					 * Block until ACTUATE frees a queue slot. The UART RX ISR
					 * continues buffering incoming bytes while this task waits.
					 */
					if (xQueueSendToBack(xCommandQueue, &cmd,
					                     portMAX_DELAY) != pdPASS) {
						UART_Println_P(PSTR("Command queue send failed"));
					}
				} else {
					UART_Println_P(PSTR("Invalid command or value"));
				}
			}
			i = 0;
			lineOverflow = 0;
		}
		else if (c == '\b' || c == 0x7F) {
			if (i > 0) i--;
		}
		else if (i < sizeof(Buffer) - 1) {
			Buffer[i++] = c;
		}
		else {
			/* Discard the rest of an overlong line until its terminator. */
			lineOverflow = 1;
		}
	}
}

//void vTestConsumerTask(void *pvParameters) {
//    Command_t cmd;
//    char debugBuffer[64];
//
//    while (1) {
//        // Block until vCommandRxTask puts a Command_t into xCommandQueue
//        if (xQueueReceive(xCommandQueue, &cmd, portMAX_DELAY) == pdPASS) {
//            // Echo parsed struct contents back over UART
//            snprintf(debugBuffer, sizeof(debugBuffer),
//                     "\r\n[RX TEST] Type: %c | Value: %d | Time: %lu ms\r\n",
//                     cmd.type, cmd.value, (unsigned long)cmd.timestamp_ms);
//
//            UART_Println(debugBuffer);
//        }
//    }
//}

void vActuateTask(void *pvParameters){
	(void)pvParameters;
	Command_t cmd;
	while(1){
		if (xQueueReceive(xCommandQueue, &cmd, portMAX_DELAY) == pdPASS){
			Command_Process(&cmd);
		}
	}
}
void vWatchdogTask(void *pvParameters)
{
	(void)pvParameters;

	uint8_t isFailsafeActive = 0;
	TickType_t xCurrentTick;
	TickType_t xLastHeartbeat;
	TickType_t xElapsedTicks;
	const TickType_t xTimeoutTicks = pdMS_TO_TICKS(500);

	taskENTER_CRITICAL();
	g_ulLastHeartbeat = xTaskGetTickCount();
	taskEXIT_CRITICAL();

	while (1) {
		/*
		 * TickType_t is 16-bit in this AVR configuration. Take an atomic
		 * snapshot because an 8-bit CPU cannot read it in one operation.
		 * Unsigned subtraction also handles the normal tick wraparound.
		 */
		taskENTER_CRITICAL();
		xCurrentTick = xTaskGetTickCount();
		xLastHeartbeat = g_ulLastHeartbeat;
		taskEXIT_CRITICAL();

		xElapsedTicks = (TickType_t)(xCurrentTick - xLastHeartbeat);

		if (xElapsedTicks >= xTimeoutTicks) {
			if (!isFailsafeActive) {
				isFailsafeActive = 1;
				Command_SetFailsafeState(1);
				UART_Println_P(PSTR("LINK LOST: actuator output forced to 0%"));
			}
		} else if (isFailsafeActive) {
			isFailsafeActive = 0;
			Command_SetFailsafeState(0);
			UART_Println_P(PSTR("LINK RESTORED: output remains safe; send a new control command"));
		}

		vTaskDelay(pdMS_TO_TICKS(100));
	}
}

void vStatusTask(void *pvParameters){
	(void)pvParameters;
	static char statusBuffer[100];
	char lastCmdType;
	int16_t lastCmdValue;
	uint8_t currentThrottle;
	int8_t currentSteering;
	uint8_t currentBrake;
	uint8_t failsafeActive;
	uint16 rxOverflowCount;

	TickType_t xLastWakeTime = xTaskGetTickCount();
	const TickType_t xFrequency = pdMS_TO_TICKS(1000);
	while(1){
		vTaskDelayUntil(&xLastWakeTime, xFrequency);

		/* Read multi-byte telemetry consistently on the 8-bit AVR. */
		taskENTER_CRITICAL();
		lastCmdType = g_lastCmdType;
		lastCmdValue = g_lastCmdValue;
		currentThrottle = g_currentThrottle;
		currentSteering = g_currentSteering;
		currentBrake = g_currentBrake;
		taskEXIT_CRITICAL();

		failsafeActive = Command_IsFailsafeActive();
		rxOverflowCount = UART_GetRxOverflowCount();

		/*
		 * This remains a modulo-16-bit uptime in the current FreeRTOS
		 * configuration. The 32-bit conversion avoids arithmetic overflow
		 * within one tick-counter cycle; it cannot prevent tick rollover.
		 */
		TickType_t statusTickSnapshot;
		taskENTER_CRITICAL();
		statusTickSnapshot = xTaskGetTickCount();
		taskEXIT_CRITICAL();

		uint32_t uptime_seconds =
			(uint32_t)statusTickSnapshot / (uint32_t)configTICK_RATE_HZ;

		snprintf_P(statusBuffer, sizeof(statusBuffer),
				 PSTR("[STATUS @ %lus] Last: %c %d | T: %u%% | S: %d | B: %u%% | FS: %u | RX overflow: %u"),
				 (unsigned long)uptime_seconds,
				 lastCmdType,
				 (int)lastCmdValue,
				 (unsigned int)currentThrottle,
				 (int)currentSteering,
				 (unsigned int)currentBrake,
				 (unsigned int)failsafeActive,
				 (unsigned int)rxOverflowCount);

		UART_Println(statusBuffer);
	}
}
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName) {
    (void)xTask;
    UART_Println_P(PSTR("!!! STACK OVERFLOW in task:"));
    UART_Println(pcTaskName);
    while(1); // halt so the message stays visible and you know exactly where it happened
}
