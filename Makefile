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

# Rule for everything saved on the PC: NEVER overwrite.
#  - a file that is new is copied;
#  - an identical file is left alone;
#  - a file that exists but differs is saved next to it with a time stamp.

# Run logs from the target -> QNX\results (not committed to git)
logs:
	mkdir -p $(WIN_RESULTS) $(BUILD)/incoming
	rm -f $(BUILD)/incoming/*.log
	scp -p 'root@$(TARGET_IP):/tmp/vitalguard-*.log' $(BUILD)/incoming/
	@for f in $(BUILD)/incoming/*.log; do n=$$(basename $$f); d=$(WIN_RESULTS)/$$n; \
	  if [ ! -e $$d ]; then cp -p $$f $$d && echo "  new      $$n"; \
	  elif cmp -s $$f $$d; then echo "  kept     $$n (already saved, identical)"; \
	  else d2=$(WIN_RESULTS)/$${n%.log}_copy-$(STAMP).log; cp -p $$f $$d2 && \
	       echo "  DIFFERS  $$n -> saved as $$(basename $$d2), original untouched"; fi; done

# Source as it is now -> QNX\versions\<version>  (version = 2nd word of VERSION.txt)
snapshot:
	@test -n "$(VERSION)" || { echo "VERSION.txt missing"; exit 1; }
	@rm -rf $(BUILD)/snap && mkdir -p $(BUILD)/snap
	@tar -cf - --exclude=./build --exclude=./results --exclude=./.git . | tar -xf - -C $(BUILD)/snap
	@d=$(PC_QNX)/versions/$(VERSION); \
	if [ ! -e $$d ]; then mkdir -p $$d && cp -rp $(BUILD)/snap/. $$d/ && echo "  snapshot: versions/$(VERSION) (new)"; \
	elif diff -rq $(BUILD)/snap $$d >/dev/null; then echo "  snapshot: versions/$(VERSION) already saved, identical"; \
	else d2=$$d-$(STAMP); mkdir -p $$d2 && cp -rp $(BUILD)/snap/. $$d2/ && \
	     echo "  snapshot: versions/$(VERSION) differs -> saved as versions/$(VERSION)-$(STAMP), original untouched"; fi

# Whole repo incl. git history -> QNX\backups\vitalguard-<date>.tar.gz (new file every time)
backup:
	mkdir -p $(PC_QNX)/backups
	@test ! -e $(PC_QNX)/backups/vitalguard-$(STAMP).tar.gz || { echo "backup exists, not overwriting"; exit 1; }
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
