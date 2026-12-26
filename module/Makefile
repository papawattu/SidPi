# kbuild part of makefile
obj-m  += sidpi.o 
sidpi-objs := src/sidpi.o 

all:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(CURDIR) modules

clean:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(CURDIR) clean

modules_install:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(CURDIR) modules_install
