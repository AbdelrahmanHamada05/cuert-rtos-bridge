# Reproducible AVR-GCC build for the ATmega32 FreeRTOS command bridge.
# Temporary CI diagnostic: report object-level SRAM use before linking.

MCU      ?= atmega32
F_CPU    ?= 16000000UL
CC       := avr-gcc
OBJCOPY  := avr-objcopy
SIZE     := avr-size

BUILD_DIR := build

INCLUDES := \
	-Isrc \
	-IFreeRTOS/include \
	-IFreeRTOS/portable

CFLAGS := \
	-mmcu=$(MCU) \
	-DF_CPU=$(F_CPU) \
	-std=gnu99 \
	-Os \
	-Wall -Wextra \
	-ffunction-sections -fdata-sections \
	$(INCLUDES)

LDFLAGS := -mmcu=$(MCU) -Wl,--gc-sections,-Map=$(BUILD_DIR)/firmware.map

APP_SOURCES := \
	src/main.c \
	src/interface.c \
	src/uart.c \
	src/actuator.c

KERNEL_SOURCES := \
	FreeRTOS/croutine.c \
	FreeRTOS/event_groups.c \
	FreeRTOS/list.c \
	FreeRTOS/queue.c \
	FreeRTOS/stream_buffer.c \
	FreeRTOS/tasks.c \
	FreeRTOS/timers.c \
	FreeRTOS/portable/port.c \
	FreeRTOS/portable/heap_1.c

SOURCES := $(APP_SOURCES) $(KERNEL_SOURCES)
OBJECTS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(SOURCES))

.PHONY: all clean size objects memory-report

all: $(BUILD_DIR)/firmware.hex size

objects: $(OBJECTS)

memory-report: $(OBJECTS)
	@echo "AVR object section sizes (.data/.bss):"
	avr-size -A $(OBJECTS)
	@echo "Largest static data symbols (BSS/data):"
	avr-nm -S --size-sort $(OBJECTS) | awk '$3 ~ /^[bBdD]$/ { print }' | tail -n 40

$(BUILD_DIR)/firmware.elf: $(OBJECTS)
	$(CC) $(LDFLAGS) $^ -o $@

$(BUILD_DIR)/firmware.hex: $(BUILD_DIR)/firmware.elf
	$(OBJCOPY) -O ihex -R .eeprom $< $@

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

size: $(BUILD_DIR)/firmware.elf
	$(SIZE) --format=avr --mcu=$(MCU) $<

clean:
	rm -rf $(BUILD_DIR)
