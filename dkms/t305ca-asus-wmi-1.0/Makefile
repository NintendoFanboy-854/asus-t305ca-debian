KVER ?= $(shell uname -r)
obj-m := asus-wmi.o asus-nb-wmi.o
ccflags-y += -I$(src)

all:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) modules

clean:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) clean
