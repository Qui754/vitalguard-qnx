# VitalGuard - build with the QNX SDP 8.0 toolchain
# Run `source ~/qnx800/qnxsdp-env.sh` first.

QCC        ?= qcc
ARCH       ?= gcc_ntox86_64
CFLAGS     ?= -V$(ARCH) -O2 -g -Wall -Wextra
LDLIBS     ?= -lm

BUILD      := build
BINS       := $(BUILD)/vg_alarm $(BUILD)/vg_sensor $(BUILD)/vg_chaos

TARGET_IP  ?= 192.168.122.190
TARGET_DIR ?= /tmp/vitalguard

all: $(BINS)

$(BUILD)/%: src/%.c src/vg_common.h | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(BUILD):
	mkdir -p $@

deploy: all
	ssh root@$(TARGET_IP) mkdir -p $(TARGET_DIR)
	scp $(BINS) scripts/start.sh scripts/stop.sh root@$(TARGET_IP):$(TARGET_DIR)/
	ssh root@$(TARGET_IP) chmod +x $(TARGET_DIR)/start.sh $(TARGET_DIR)/stop.sh

clean:
	rm -rf $(BUILD)

.PHONY: all deploy clean
