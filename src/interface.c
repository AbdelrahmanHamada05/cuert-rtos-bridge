#include "interface.h"
#include <avr/pgmspace.h>
#include "std_types.h"
#include <stdio.h>

volatile TickType_t g_ulLastHeartbeat = 0;
volatile char g_lastCmdType          = 'N';
volatile int16_t g_lastCmdValue      = 0;
volatile uint8_t g_currentThrottle   = 0;
volatile int8_t g_currentSteering    = 0;
volatile uint8_t g_currentBrake      = 0;

/*
 * The requested output is separate from the output actually sent to the
 * actuator. Brake and communication-failsafe states always override it.
 */
static volatile uint8_t g_requestedOutput = 0;
static volatile uint8_t g_failsafeActive = 0;
static volatile uint8_t g_commandEpoch = 0;

static void ApplyActuatorOutput(void)
{
    uint8_t output;

    taskENTER_CRITICAL();
    if (g_currentBrake > 0 || g_failsafeActive) {
        output = 0;
    } else {
        output = g_requestedOutput;
    }

    /*
     * This is a single-byte driver update. Keep it inside the same short
     * critical section so the lower-priority watchdog cannot apply a stale
     * snapshot after ACTUATE has processed a newer command.
     */
    Actuator_SetOutput(output);
    taskEXIT_CRITICAL();
}

uint8 Command_IsFailsafeActive(void)
{
    uint8 active;

    taskENTER_CRITICAL();
    active = g_failsafeActive;
    taskEXIT_CRITICAL();

    return active;
}

uint8 Command_GetEpoch(void)
{
    uint8 epoch;

    taskENTER_CRITICAL();
    epoch = g_commandEpoch;
    taskEXIT_CRITICAL();

    return epoch;
}

void Command_SetFailsafeState(uint8 active)
{
    taskENTER_CRITICAL();

    if (active != 0U) {
        if (!g_failsafeActive) {
            /* Invalidate commands already waiting in the RX/ACTUATE path. */
            g_commandEpoch++;
        }
        g_failsafeActive = 1U;

        /* Never resume a stale throttle/steering request after link loss. */
        g_requestedOutput = 0;
        g_currentThrottle = 0;
        g_currentSteering = 0;
    } else {
        g_failsafeActive = 0U;
    }

    taskEXIT_CRITICAL();

    ApplyActuatorOutput();
}

void Command_Process(const Command_t *cmd)
{
    uint8 locked;
    static char buffer[64];

    if (cmd == NULL) {
        return;
    }

    /*
     * Only commands parsed in the current failsafe epoch may refresh the
     * heartbeat or clear communication failsafe. This prevents commands
     * already queued before link loss from reviving old actuator requests.
     */
    taskENTER_CRITICAL();
    if (cmd->epoch != g_commandEpoch) {
        locked = 1U;
    } else {
        locked = 0U;
        g_ulLastHeartbeat = xTaskGetTickCount();
        g_lastCmdType = cmd->type;
        g_lastCmdValue = cmd->value;
        g_failsafeActive = 0U;
    }

    /*
     * A stale non-zero BRAKE is still honored because asserting the brake
     * lock is the conservative action. A stale BRAKE 0 is not allowed to
     * release a lock after the link has failed.
     */
    if (locked && cmd->type == 'B' && cmd->value > 0 && cmd->value <= 100) {
        g_currentBrake = (uint8_t)cmd->value;
        g_currentThrottle = 0;
        g_currentSteering = 0;
        g_requestedOutput = 0;
    }
    taskEXIT_CRITICAL();

    if (locked) {
        if (cmd->type == 'B' && cmd->value > 0 && cmd->value <= 100) {
            ApplyActuatorOutput();
            UART_Println_P(PSTR("Stale BRAKE command honored: output forced to 0%"));
        } else {
            UART_Println_P(PSTR("Stale queued command discarded after link loss"));
        }
        return;
    }

    switch (cmd->type) {
    case 'T':
        if (cmd->value >= 0 && cmd->value <= 100) {
            taskENTER_CRITICAL();
            locked = (g_currentBrake > 0U || g_failsafeActive != 0U);
            if (!locked) {
                g_currentThrottle = (uint8_t)cmd->value;
                g_currentSteering = 0;
                g_requestedOutput = (uint8_t)cmd->value;
            }
            taskEXIT_CRITICAL();

            if (locked) {
                UART_Println_P(PSTR("Throttle ignored: brake/failsafe active"));
            } else {
                ApplyActuatorOutput();
                snprintf_P(buffer, sizeof(buffer),
                         PSTR("Throttle set to %d%%"), (int)cmd->value);
                UART_Println(buffer);
            }
        } else {
            UART_Println_P(PSTR("Invalid THROTTLE value"));
        }
        break;

    case 'S':
        if (cmd->value >= -100 && cmd->value <= 100) {
            taskENTER_CRITICAL();
            locked = (g_currentBrake > 0U || g_failsafeActive != 0U);
            if (!locked) {
                g_currentThrottle = 0;
                g_currentSteering = (int8_t)cmd->value;

                /* LED-only demonstration mapping: -100..100 to 0..100%. */
                g_requestedOutput =
                    (uint8_t)(((int16_t)cmd->value + 100) / 2);
            }
            taskEXIT_CRITICAL();

            if (locked) {
                UART_Println_P(PSTR("Steer ignored: brake/failsafe active"));
            } else {
                ApplyActuatorOutput();
                snprintf_P(buffer, sizeof(buffer),
                         PSTR("Steer set to %d"), (int)cmd->value);
                UART_Println(buffer);
            }
        } else {
            UART_Println_P(PSTR("Invalid STEER value"));
        }
        break;

    case 'B':
        if (cmd->value >= 0 && cmd->value <= 100) {
            taskENTER_CRITICAL();
            g_currentBrake = (uint8_t)cmd->value;

            /*
             * Option A: every non-zero brake command forces zero output.
             * BRAKE 0 releases the lock but does not restore stale output.
             */
            g_requestedOutput = 0;
            g_currentThrottle = 0;
            g_currentSteering = 0;
            taskEXIT_CRITICAL();

            ApplyActuatorOutput();

            if (cmd->value > 0) {
                snprintf_P(buffer, sizeof(buffer),
                         PSTR("Brake lock active (command value %d): output forced to 0%%"),
                         (int)cmd->value);
            } else {
                snprintf_P(buffer, sizeof(buffer),
                         PSTR("Brake lock released; output remains at 0%%"));
            }
            UART_Println(buffer);
        } else {
            UART_Println_P(PSTR("Invalid BRAKE value"));
        }
        break;

    case 'P':
        /* PING refreshes the heartbeat but never changes the output or brake. */
        snprintf_P(buffer, sizeof(buffer),
                 PSTR("Ping received at %lu ms"),
                 (unsigned long)cmd->timestamp_ms);
        UART_Println(buffer);
        break;

    default:
        UART_Println_P(PSTR("Unknown command type"));
        break;
    }
}
