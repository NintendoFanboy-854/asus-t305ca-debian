KVER ?= $(shell uname -r)
obj-m := ipu-bridge.o dw9714.o ov13850.o ov5670.o

all:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) modules

clean:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) clean
