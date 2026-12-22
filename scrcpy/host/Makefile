# The CIC's own Android mirroring code on a Mac (Homebrew libusb and mbedtls@3).
C := ../../cpl/src
MBED ?= /usr/local/opt/mbedtls@3
SRC := $(C)/cic/adb.c $(C)/cic/android_mirror.c $(C)/cic/dsp_h264.c $(C)/common/cp_log.c
mirror_bench: mirror_bench.c $(SRC) $(C)/cic/adb.h $(C)/cic/android_mirror.h
	$(CC) -O1 -g -std=gnu99 -Wall -Wno-unused-parameter $(SAN) -I$(C)/cic -I$(C)/common -I$(MBED)/include \
	  $(shell pkg-config --cflags libusb-1.0) -o $@ mirror_bench.c $(SRC) -L$(MBED)/lib -lmbedcrypto $(shell pkg-config --libs libusb-1.0)
# The CIC's own USB code too, over a fake io-usb: MIRROR_TCP=port ./cic_bench ... with fake_adbd.py on that port.
cic_bench: mirror_bench.c fake_usbdi.c fake_usbdi.h $(SRC) $(C)/cic/usb_adb_qnx.c
	$(CC) -O1 -g -std=gnu99 -w $(SAN) -D__QNX__ -DCP_USBDI_H='"fake_usbdi.h"' -include mac_compat.h -I. -I$(C)/cic -c -o usb_cic.o -I$(C)/common $(C)/cic/usb_adb_qnx.c
	$(CC) -O1 -g -std=gnu99 -w $(SAN) -DCIC_USB -I. -I$(C)/cic -I$(C)/common -I$(MBED)/include $(shell pkg-config --cflags libusb-1.0) \
	  -o $@ mirror_bench.c fake_usbdi.c usb_cic.o $(SRC) -L$(MBED)/lib -lmbedcrypto $(shell pkg-config --libs libusb-1.0)
clean:
	rm -rf mirror_bench cic_bench usb_cic.o mirror_bench.dSYM
.PHONY: clean
