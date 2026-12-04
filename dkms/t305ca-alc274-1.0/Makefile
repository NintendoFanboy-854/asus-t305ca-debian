KVER ?= $(shell uname -r)
snd-hda-codec-realtek-objs := patch_realtek.o
obj-m += snd-hda-codec-realtek.o
ccflags-y += -I$(src)

all:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) modules

clean:
	$(MAKE) -C /lib/modules/$(KVER)/build M=$(PWD) clean
