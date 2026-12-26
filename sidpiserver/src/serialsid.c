#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <fcntl.h>
#include <sys/mman.h>

#include "serialsid.h"
#include "rpi.h"

#define SER 	17
#define SCLK 	3
#define RCLK 	2
#define CS 		27

static struct pi_hw hw;
uint8_t reset = 1;
unsigned int bit_counter = 0;

void set_output(uint8_t pin) {
	pi_gpio_output(&hw, pin);
} // set_output

void write_bit(uint8_t bit) {

	pi_gpio_clear(&hw, 1 << SCLK);
	pi_gpio_clear(&hw, 1 << RCLK);

	if(bit == 1) {
		printf("Setting bit true : bitcount %d : bit %d\n",bit_counter,bit);
		pi_gpio_set(&hw, 1 << SER);
	} else if(bit == 0) {
		printf("Setting bit false : bitcount %d : bit %d\n",bit_counter,bit);
		pi_gpio_clear(&hw, 1 << SER);
	} else {
		perror("can only pass 1 or 0 to write_bit.\n");
	}
	pi_gpio_set(&hw, 1 << RCLK);
	delay();
	pi_gpio_clear(&hw, 1 << RCLK);

	bit_counter ++;
} // write_bit

void setup_sid() {

	if (mmap_devices() == -1) {
		fprintf(stderr, "setup_sid: failed to map devices, aborting.\n");
		return;
	}

	set_output(SER);
	set_output(RCLK);
	set_output(SCLK);
	set_output(CS);

	pi_clock_start(&hw, SID_CLOCK_PAL);

	//reset_sid();
} // setup_sid

void reset_sid() {
	reset = 0;
	write_sid(0,0);
	reset = 1;
} // reset_sid

void write_sid(uint8_t addr,uint8_t data) {

	int i;
	data &= 0xff;
	addr &= 0x1f;

	printf("Addr %d Data %d\n",addr,data);

	for(i = 7;i >= 0;i--) {
		write_bit((data >> i) & 1);
	}

	write_bit(0); // NC
	write_bit(0); // NC

	write_bit(reset);

	for(i = 4;i >= 0;i--) {
		write_bit((addr >> i) & 1);
	}

	pi_gpio_set(&hw, 1 << SCLK);
	delay();
	pi_gpio_clear(&hw, 1 << SCLK);
	pi_gpio_clear(&hw, 1 << CS);
	delay();
	pi_gpio_set(&hw, 1 << CS);
	printf("Bit counter is %d\n",bit_counter);

} // write_sid

void delay() {

} // delay

int mmap_devices() {
	return rpi_open(&hw);
} // mmap_devices
