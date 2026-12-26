/* Runs the shared hardware code against simulated registers for every Pi model */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint32_t hw_read(void *addr);
static void hw_write(uint32_t value, void *addr);

#define PIHW_IOMEM
#define PIHW_READ(addr)		hw_read(addr)
#define PIHW_WRITE(value, addr)	hw_write(value, addr)
#define PIHW_DELAY_US(us)	((void) (us))
#define PIHW_DIV64(a, b)	((a) / (b))
#include "../../common/pihw.h"

static _Alignas(4) unsigned char gpio[0x30000], clk[0x4000];
static struct pi_hw hw = { NULL, gpio, clk };
static const struct sid_pins *pins;
static uint32_t levels;
static int regs[32], writes, resets;

#define CHECK(cond) do { if (!(cond)) { \
	fprintf(stderr, "%s, line %d: %s\n", hw.soc->compatible, __LINE__, #cond); exit(1); } } while (0)

static uint32_t hw_read(void *addr) {
	return *(uint32_t *) addr;
}

/* The SID takes the bus on the rising edge of CS */
static void set_levels(uint32_t now) {
	uint32_t rising = now & ~levels;
	int i, reg = 0, val = 0;

	levels = now;
	if (pins->res != PIHW_NO_PIN && (rising & (1u << pins->res)))
		resets++;
	if (!(rising & (1u << pins->cs)))
		return;
	for (i = 0; i < 5; i++)
		reg |= (int) (now >> pins->addr[i] & 1) << i;
	for (i = 0; i < 8; i++)
		val |= (int) (now >> pins->data[i] & 1) << i;
	regs[reg] = val;
	writes++;
}

static void hw_write(uint32_t value, void *addr) {
	unsigned char *p = addr;

	if (p < gpio || p >= gpio + sizeof gpio) {
		*(uint32_t *) addr = value;
		return;
	}
	if (hw.soc->rp1) {
		switch (p - gpio) {
		case 0x12000: set_levels(levels | value); return;
		case 0x13000: set_levels(levels & ~value); return;
		case 0x12004: *(uint32_t *) (gpio + 0x10004) |= value; return;
		}
	} else {
		switch (p - gpio) {
		case 0x1c: set_levels(levels | value); return;
		case 0x28: set_levels(levels & ~value); return;
		}
	}
	*(uint32_t *) addr = value;
}

static int function(int pin) {
	if (hw.soc->rp1)
		return hw_read(gpio + pin * 8 + 4) & 0x1f;
	return hw_read(gpio + pin / 10 * 4) >> (pin % 10 * 3) & 7;
}

static double clock_hz(void) {
	uint32_t div;

	if (hw.soc->rp1) {
		CHECK(hw_read(clk + 0x174) == 1u << 11);
		CHECK(hw_read(clk) & 1);
		return hw.soc->osc / (hw_read(clk + 0x178) + hw_read(clk + 0x17c) / 4294967296.0);
	}
	CHECK(hw_read(clk + 0x70) == 0x5A000211);	/* password, MASH 1, enabled, crystal */
	div = hw_read(clk + 0x74) & 0xffffff;
	return hw.soc->osc / (div / 4096.0);
}

static void check_board(const struct sid_pins *board) {
	static const int clocks[] = { SID_CLOCK_PAL, SID_CLOCK_NTSC };
	int i, out = hw.soc->rp1 ? 5 : 1;

	pins = board;
	levels = 0;
	resets = writes = 0;
	memset(gpio, 0xff, sizeof gpio);	/* leftovers from whatever ran before */
	memset(clk, 0, sizeof clk);
	memset(regs, 0xff, sizeof regs);

	for (i = 0; i < 2; i++) {
		double error;

		sid_bus_init(&hw, pins, clocks[i]);
		error = clock_hz() / clocks[i] - 1;
		CHECK(error < 0.0002 && error > -0.0002);	/* 0.35 cents */
	}
	CHECK(resets == (pins->res == PIHW_NO_PIN ? 0 : 2));
	for (i = 0; i < SID_REGISTERS; i++)
		CHECK(regs[i] == 0);

	CHECK(function(PIHW_CLK_PIN) == (hw.soc->rp1 ? 0 : 4));
	CHECK(function(pins->cs) == out);
	if (pins->res != PIHW_NO_PIN)
		CHECK(function(pins->res) == out);
	for (i = 0; i < 8; i++)
		CHECK(function(pins->data[i]) == out);
	for (i = 0; i < 5; i++)
		CHECK(function(pins->addr[i]) == out);

	for (i = 0; i < 32 * 256; i++) {
		writes = 0;
		sid_bus_write(&hw, pins, i >> 8, i & 0xff);
		CHECK(writes == 1);
		CHECK(regs[i >> 8] == (i & 0xff));
	}
	if (pins->res != PIHW_NO_PIN)
		CHECK(levels & (1u << pins->res));	/* not left in reset */
}

int main(void) {
	size_t i;

	for (i = 0; i < PI_SOC_COUNT; i++) {
		hw.soc = &pi_socs[i];
		check_board(&sid_pins_b);
		check_board(&sid_pins_d);
	}
	printf("pihw: ok, %zu models\n", i);
	return 0;
}
