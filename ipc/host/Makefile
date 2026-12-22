# Host bench for the IP camera path (macOS with Homebrew libusb, or Linux with libusb-1.0-dev).
# The lwIP sources come from cpl's submodule: git submodule update --init cpl/third_party/lwip
LWIP := ../../cpl/third_party/lwip/src

LWIP_SRC := $(wildcard $(LWIP)/core/*.c) $(wildcard $(LWIP)/core/ipv4/*.c) $(LWIP)/netif/ethernet.c
SRC := bench.c ../src/net/rndis.c ../src/rtsp/rtsp_client.c ../../cpl/src/cic/dsp_h264.c

CFLAGS ?= -O2 -g
CFLAGS += -std=gnu99 -Wall -Wno-unused-function -I. -I$(LWIP)/include $(shell pkg-config --cflags libusb-1.0)
LDLIBS += $(shell pkg-config --libs libusb-1.0)

ipc_bench: $(SRC) $(LWIP_SRC) lwipopts.h arch/cc.h
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LWIP_SRC) $(LDLIBS)

# The CIC's own transport against a fake io-usb and a fake phone (cic_test.c): no phone, no libusb. REC: a recording
# of ipc_bench.
CPL := ../../cpl
REC ?= out.h264
CIC_LWIP := $(addprefix $(CPL)/third_party/lwip/,$(shell awk '$$1 == "lwip" {print $$2}' $(CPL)/third_party/sources.txt))
CIC_SRC := cic_test.c ../src/net/rndis.c ../src/rtsp/rtsp_client.c $(CPL)/src/lwip_port/sys_arch.c \
	$(addprefix $(CPL)/src/,cic/ipcam.c cic/usb_rndis_qnx.c cic/dsp_h264.c net/cp_net.c net/ncm.c net/cp_net_eth.c net/cp_dhcpd.c common/cp_log.c)
CIC_FLAGS := -O1 -g -std=gnu99 -w -include mac_compat.h -DCP_USBDI_H='"fake_usbdi.h"' -I$(CPL)/src/lwip_port \
	-I$(LWIP)/include -I$(CPL)/src/common -I$(CPL)/src -I$(CPL)/src/cic -I../src -I. $(SAN)

cic_test: $(CIC_SRC) $(CIC_LWIP) fake_usbdi.h mac_compat.h $(CPL)/src/lwip_port/lwipopts.h $(CPL)/src/cic/ipcam.h
	mkdir -p obj && cd obj && $(CC) $(CIC_FLAGS:-I%=-I../%) -D__QNX__ -c ../$(CPL)/src/cic/usb_rndis_qnx.c
	$(CC) $(CIC_FLAGS) -o $@ $(filter-out %/usb_rndis_qnx.c,$(CIC_SRC)) obj/usb_rndis_qnx.o $(CIC_LWIP) -lpthread

# One process pair a scenario, all at once: about 17 s.
SCENARIOS := play late unplug stall format cavlc nodhcp cancel
test: cic_test rtsp_test replay_test cabac.h264
	@./rtsp_test
	@./replay_test
	@$(MAKE) --no-print-directory -k -j8 $(SCENARIOS:%=run-%)
run-cavlc: cic_test
	@./cic_test cavlc $(REC)
run-%: cic_test
	@./cic_test $* cabac.h264

# The recording (a phone's Baseline stream) as Main with CABAC, the only entropy coding the DSP's decoder has.
cabac.h264: $(REC)
	ffmpeg -v error -y -i $(REC) -c:v libx264 -profile:v main -preset veryfast -b:v 2M -g 30 -bf 0 -bsf:v filter_units=remove_types=6 $@

rtsp_test: rtsp_test.c ../src/rtsp/rtsp_client.c ../src/rtsp/rtsp_client.h
	$(CC) -O1 -g -std=gnu99 -Wall -I../src -o $@ rtsp_test.c ../src/rtsp/rtsp_client.c

replay_test: replay_test.c $(CPL)/src/cic/replay_wait.h
	$(CC) -O1 -g -std=gnu99 -Wall -I$(CPL)/src/cic -o $@ replay_test.c

# The CIC's own H.264 decoder on the Mac: ./dsp_check recording.h264 before a new camera goes into the car.
AVC := ../../com/c64avc
dsp_check: dsp_check.c $(wildcard $(AVC)/src/*.c)
	$(CC) -O2 -std=gnu99 -w -I$(AVC)/src -I$(AVC)/shim/c64x -I$(AVC)/shim -o $@ $^

clean:
	rm -rf ipc_bench cic_test rtsp_test replay_test dsp_check cabac.h264 obj

.PHONY: clean test
