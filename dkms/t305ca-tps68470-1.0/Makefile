KVER ?= $(shell uname -r)
intel_skl_int3472_tps68470-objs := tps68470.o tps68470_board_data.o
obj-m += intel_skl_int3472_tps68470.o
obj-m += clk-tps68470.o
obj-m += gpio-tps68470.o
obj-m += tps68470-regulator.o
ccflags-y += -I$(src)

all:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) modules

clean:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) clean
