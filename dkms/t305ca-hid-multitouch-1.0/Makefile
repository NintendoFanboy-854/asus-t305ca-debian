KVER ?= $(shell uname -r)
obj-m := hid-multitouch.o
ccflags-y += -I$(src)

all:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) modules

clean:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) clean
