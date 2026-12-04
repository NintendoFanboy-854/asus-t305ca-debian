snd-hda-codec-realtek-objs := patch_realtek.o
obj-m += snd-hda-codec-realtek.o
ccflags-y += -I$(src)

all:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules

clean:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean
