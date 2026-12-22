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

clean:
	rm -f ipc_bench out.h264

.PHONY: clean
