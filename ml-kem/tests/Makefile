# Standalone ML-KEM test and metrics suite.
#
# Run from ml-kem/tests/:
#   make run-qemu PLATFORM=qemu
#   make PLATFORM=stm32
#   make flash-stm32 PLATFORM=stm32
#   make symbols PLATFORM=qemu
#
# Optional:
#   make run-qemu PLATFORM=qemu REPEATS=5

PREFIX ?= arm-none-eabi
CC := $(PREFIX)-gcc
LD := $(PREFIX)-gcc
OBJCOPY := $(PREFIX)-objcopy
NM := $(PREFIX)-nm
SIZE := $(PREFIX)-size
PYTHON ?= python3
QEMU ?= qemu-system-arm

.DEFAULT_GOAL := all

PLATFORM ?= qemu
Q ?= @

ROOT := ..
COMMON := ../../common
OPENCM3_DIR := ../../libopencm3

BUILD := obj/$(PLATFORM)
ELF_DIR := elf
BIN_DIR := bin

C_SOURCES := test_suite.c kem.c indcpa.c poly.c polyvec.c ntt.c reduce.c cbd.c verify.c symmetric-shake.c fips202.c
ASM_SOURCES := keccakf1600.S ntt_asm.S invntt_asm.S
C_OBJS := $(addprefix $(BUILD)/,$(C_SOURCES:.c=.c.o))
ASM_OBJS := $(addprefix $(BUILD)/,$(ASM_SOURCES:.S=.S.o))

VPATH := . $(ROOT) $(COMMON) $(COMMON)/mps2

ARCH_FLAGS := -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16
WARN_FLAGS := -Wall -Wextra -Wimplicit-function-declaration \
	-Wredundant-decls -Wmissing-prototypes -Wstrict-prototypes \
	-Wundef -Wshadow

ifdef REPEATS
CFLAGS += -DBENCH_REPEATS=$(REPEATS)
endif

ifeq ($(PLATFORM),qemu)
CFLAGS += -O3 $(WARN_FLAGS) $(ARCH_FLAGS) \
	-I. -I$(ROOT) -I$(COMMON) -I$(COMMON)/mps2 \
	-fno-common -MD -DMPS2_AN386
LIB_C_SOURCES := hal-mps2.c randombytes.c
LIB_ASM_SOURCES := startup_MPS2.S
LIB_OBJS := $(addprefix $(BUILD)/,$(LIB_C_SOURCES:.c=.c.o)) \
	$(addprefix $(BUILD)/,$(LIB_ASM_SOURCES:.S=.S.o))
LDSCRIPT := $(BUILD)/ldscript.ld
LDFLAGS += --specs=nosys.specs \
	-Wl,--wrap=_sbrk -Wl,--wrap=_close -Wl,--wrap=_isatty \
	-Wl,--wrap=_kill -Wl,--wrap=_lseek -Wl,--wrap=_read \
	-Wl,--wrap=_write -Wl,--wrap=_fstat -Wl,--wrap=_getpid \
	-Wl,--no-warn-rwx-segments -ffreestanding \
	-T$(LDSCRIPT) $(ARCH_FLAGS)
LDLIBS +=
TARGET := $(BIN_DIR)/$(PLATFORM)/test_suite.bin

$(LDSCRIPT): $(COMMON)/mps2/MPS2.ld
	@echo "  GENLNK  $@"
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) -x assembler-with-cpp -E -Wp,-P \
		-I$(COMMON)/mps2 -DDATA_IN_FLASH $< -o $@

$(BUILD)/startup_MPS2.S.o: startup_MPS2.S
	@echo "  AS      $@"
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) -c -o $@ $(CFLAGS) -DDATA_IN_FLASH $<

run-qemu: $(TARGET)
	$(QEMU) -M mps2-an386 -nographic -semihosting -kernel $(TARGET)

else ifeq ($(PLATFORM),stm32)
CFLAGS += -O3 $(WARN_FLAGS) $(ARCH_FLAGS) \
	-I. -I$(ROOT) -I$(COMMON) -I$(OPENCM3_DIR)/include \
	-fno-common -MD -DSTM32F4 -DSTM32F407VG
LIB_C_SOURCES := hal-stm32f4.c randombytes.c
LIB_OBJS := $(addprefix $(BUILD)/,$(LIB_C_SOURCES:.c=.c.o))
LDSCRIPT := $(COMMON)/stm32f405x6.ld
LDFLAGS += -L$(OPENCM3_DIR)/lib --specs=nosys.specs \
	-Wl,--wrap=_close -Wl,--wrap=_isatty -Wl,--wrap=_kill \
	-Wl,--wrap=_lseek -Wl,--wrap=_read -Wl,--wrap=_write \
	-Wl,--wrap=_fstat -Wl,--wrap=_getpid \
	-nostartfiles -Wl,--no-warn-rwx-segments -ffreestanding \
	-T$(LDSCRIPT) $(ARCH_FLAGS)
LDLIBS += -lopencm3_stm32f4
TARGET := $(BIN_DIR)/$(PLATFORM)/test_suite.bin

flash-stm32: $(TARGET)
	st-flash --reset write $(TARGET) 0x8000000

else
$(error Invalid PLATFORM '$(PLATFORM)'. Valid values: qemu, stm32)
endif

OBJS := $(C_OBJS) $(ASM_OBJS) $(LIB_OBJS)
ELF := $(ELF_DIR)/$(PLATFORM)/test_suite.elf

CFLAGS += $(EXTRA_CFLAGS)

all: $(TARGET)

$(ELF): $(OBJS) $(LDSCRIPT)
	@echo "  LD      $@"
	$(Q)mkdir -p $(@D)
	$(Q)$(LD) $(LDFLAGS) -o $@ $(OBJS) \
		-Wl,--start-group $(LDLIBS) -Wl,--end-group

$(TARGET): $(ELF)
	@echo "  OBJCOPY $@"
	$(Q)mkdir -p $(@D)
	$(Q)$(OBJCOPY) -Obinary $< $@

$(BUILD)/%.c.o: %.c
	@echo "  CC      $@"
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) -c -o $@ $(CFLAGS) $<

$(BUILD)/%.S.o: %.S
	@echo "  AS      $@"
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) -c -o $@ $(CFLAGS) $<

symbols: $(ASM_OBJS)
	@echo "SIZE,symbol,object,bytes"
	@for obj in $(ASM_OBJS); do \
		$(NM) -S --defined-only $$obj | \
		awk -v o=$$obj '$$3 ~ /^[Tt]$$/ { printf "SIZE,%s,%s,%s\n", $$4, o, $$2 }'; \
	done

sizes: $(OBJS)
	@$(SIZE) $(OBJS)

report:
	@test -n "$(LOG)" || (echo "Usage: make report PLATFORM=stm32 LOG=board.log" >&2; exit 1)
	@$(PYTHON) report_metrics.py --platform $(PLATFORM) $(LOG)

clean:
	rm -rf obj bin elf

.PHONY: all run-qemu flash-stm32 symbols sizes report clean
