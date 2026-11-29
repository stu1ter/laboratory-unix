obj-m += lab4.o

KDIR := /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

insmod:
	sudo insmod lab_workqueue.ko

rmmod:
	sudo rmmod lab_workqueue

status:
	cat /proc/tsulab

start:
	@echo "start 3" | sudo tee /proc/tsulab

dmesg:
	dmesg | tail -n 40
