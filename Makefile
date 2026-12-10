# VitalGuard - build with the QNX SDP 8.0 toolchain
# Run `source ~/qnx800/qnxsdp-env.sh` first.

QCC        ?= qcc
ARCH       ?= gcc_ntox86_64
CFLAGS     ?= -V$(ARCH) -O2 -g -Wall -Wextra
LDLIBS     ?= -lm

BUILD      := build
BINS       := $(BUILD)/vg_alarm $(BUILD)/vg_sensor $(BUILD)/vg_chaos $(BUILD)/vg_supervisor $(BUILD)/vg_ctl

TARGET_IP  ?= 192.168.122.190
TARGET_DIR ?= /tmp/vitalguard

all: $(BINS)

$(BUILD)/%: src/%.c src/vg_common.h | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(BUILD):
	mkdir -p $@

deploy: all
	ssh root@$(TARGET_IP) "mkdir -p $(TARGET_DIR) && cd $(TARGET_DIR) && rm -f $(notdir $(BINS))"
	scp $(BINS) scripts/start.sh scripts/stop.sh config/vitalguard.conf root@$(TARGET_IP):$(TARGET_DIR)/
	ssh root@$(TARGET_IP) "cd $(TARGET_DIR) && chmod +x start.sh stop.sh && ./vg_supervisor -w -c vitalguard.conf"

# ---- Saving to the PC disk (primary home; GitHub is an extra copy) ----
PC_QNX      ?= /mnt/c/SecureData_WHITE_PC/DEV/QNX
WIN_RESULTS ?= $(PC_QNX)/results
VERSION     ?= $(shell awk 'NR==1{print $$2}' VERSION.txt 2>/dev/null)
STAMP       := $(shell date +%Y%m%d-%H%M%S)

# Run logs from the target -> QNX\results (not committed to git)
logs:
	mkdir -p $(WIN_RESULTS)
	scp 'root@$(TARGET_IP):/tmp/vitalguard-*.log' $(WIN_RESULTS)/
	@ls -1t $(WIN_RESULTS)/*.log | head -5

# Source as it is now -> QNX\versions\<version>  (version = 2nd word of VERSION.txt)
snapshot:
	@test -n "$(VERSION)" || { echo "VERSION.txt missing"; exit 1; }
	mkdir -p $(PC_QNX)/versions/$(VERSION)
	tar -cf - --exclude=./build --exclude=./results --exclude=./.git . | tar -xf - -C $(PC_QNX)/versions/$(VERSION)
	@echo "snapshot: versions/$(VERSION)"

# Whole repo incl. git history -> QNX\backups\vitalguard-<date>.tar.gz
backup:
	mkdir -p $(PC_QNX)/backups
	tar -czf $(PC_QNX)/backups/vitalguard-$(STAMP).tar.gz --exclude=./build .
	@ls -1t $(PC_QNX)/backups | head -3

# End of every session: logs (if the VM is up) + snapshot + backup
save:
	-$(MAKE) --no-print-directory logs
	$(MAKE) --no-print-directory snapshot backup
	@echo "Saved to $(PC_QNX): results/, versions/$(VERSION)/, backups/"

clean:
	rm -rf $(BUILD)

.PHONY: all deploy logs snapshot backup save clean
