/*
 * pihw.h: Raspberry Pi GPIO and clock output, and the SidPi board wiring.
 *
 * Shared by the kernel module and sidpiserver. The includer must first define
 *   PIHW_READ(addr), PIHW_WRITE(value, addr)  32-bit register access
 *   PIHW_IOMEM                                __iomem in the kernel, else empty
 *   PIHW_DELAY_US(us)
 *   PIHW_DIV64(a, b)                          64-bit by 32-bit division
 *
 * Pi 0 to 4 have the same GPIO block at different addresses. On the Pi 5 the
 * header is driven by a separate chip, RP1, with a different register layout.
 */
#ifndef PIHW_H_
#define PIHW_H_

#include "pihw_clocks.h"
#ifndef __KERNEL__
#include <string.h>
#endif

#define PIHW_CLK_PIN	4	/* GPCLK0, wired to the SID clock on all boards */
#define PIHW_NO_PIN	-1

struct pi_soc {
	const char *compatible;		/* device tree name */
	const char *name;
	int rp1;
	unsigned long long gpio_phys, clock_phys;
	unsigned int gpio_size, clock_size;
	unsigned int osc;		/* crystal, Hz */
};

#define PIHW_BCM(compat, name, base, osc) \
	{ compat, name, 0, (base) + 0x200000ULL, (base) + 0x101000ULL, 0x1000, 0x1000, osc }

/* The bcm27xx names for the first three generations are used by older Raspberry Pi kernels */
static const struct pi_soc pi_socs[] = {
	PIHW_BCM("brcm,bcm2835", "Pi 1/Zero", 0x20000000ULL, 19200000),
	PIHW_BCM("brcm,bcm2708", "Pi 1/Zero", 0x20000000ULL, 19200000),
	PIHW_BCM("brcm,bcm2836", "Pi 2", 0x3F000000ULL, 19200000),
	PIHW_BCM("brcm,bcm2709", "Pi 2", 0x3F000000ULL, 19200000),
	PIHW_BCM("brcm,bcm2837", "Pi 3/Zero 2", 0x3F000000ULL, 19200000),
	PIHW_BCM("brcm,bcm2710", "Pi 3/Zero 2", 0x3F000000ULL, 19200000),
	PIHW_BCM("brcm,bcm2711", "Pi 4", 0xFE000000ULL, 54000000),
	{ "brcm,bcm2712", "Pi 5", 1, 0x1F000D0000ULL, 0x1F00018000ULL, 0x30000, 0x4000, 50000000 },
};
#define PI_SOC_COUNT (sizeof(pi_socs) / sizeof(pi_socs[0]))

struct pi_hw {
	const struct pi_soc *soc;
	unsigned char PIHW_IOMEM *gpio;
	unsigned char PIHW_IOMEM *clock;
};

/* BCM283x/2711 GPIO, byte offsets */
#define BCM_GPSET0	0x1c
#define BCM_GPCLR0	0x28
/* BCM283x/2711 clock manager */
#define BCM_GP0CTL	0x70
#define BCM_GP0DIV	0x74
#define BCM_CM_PASSWORD	0x5A000000u
#define BCM_CM_SRC_OSC	1u
#define BCM_CM_ENABLE	(1u << 4)
#define BCM_CM_BUSY	(1u << 7)
#define BCM_CM_MASH_1	(1u << 9)	/* without MASH the fraction is ignored */

/* RP1 GPIO, byte offsets from IO_BANK0 */
#define RP1_CTRL(pin)	((pin) * 8 + 4)
#define RP1_RIO_OUT	0x10000
#define RP1_RIO_OE	0x10004
#define RP1_PAD(pin)	(0x20000 + 4 + (pin) * 4)
#define RP1_SET		0x2000		/* aliases that set or clear bits */
#define RP1_CLR		0x3000
#define RP1_CTRL_MASK	0xf01fu		/* function select and output overrides */
#define RP1_FUNC_GPCLK	0u
#define RP1_FUNC_RIO	5u
#define RP1_PAD_OD	(1u << 7)	/* output disable */
/* RP1 clocks */
#define RP1_GPCLK_OE	0x000
#define RP1_GP0_CTRL	0x174
#define RP1_GP0_INT	0x178
#define RP1_GP0_FRAC	0x17c
#define RP1_CLK_ENABLE	(1u << 11)
#define RP1_CLK_AUXSRC	0x3e0u		/* 0 selects the crystal */

static inline void pi_gpio_set(const struct pi_hw *hw, unsigned int mask)
{
	PIHW_WRITE(mask, hw->gpio + (hw->soc->rp1 ? RP1_RIO_OUT + RP1_SET : BCM_GPSET0));
}

static inline void pi_gpio_clear(const struct pi_hw *hw, unsigned int mask)
{
	PIHW_WRITE(mask, hw->gpio + (hw->soc->rp1 ? RP1_RIO_OUT + RP1_CLR : BCM_GPCLR0));
}

/* Writes to RP1 are buffered on their way over PCIe. Reading back makes sure
 * they have arrived before a delay is timed. */
static inline void pi_gpio_sync(const struct pi_hw *hw)
{
	if (hw->soc->rp1)
		(void) PIHW_READ(hw->gpio + RP1_RIO_OUT);
}

static inline void pi_gpio_function(const struct pi_hw *hw, int pin, unsigned int bcm, unsigned int rp1)
{
	if (hw->soc->rp1) {
		PIHW_WRITE(PIHW_READ(hw->gpio + RP1_PAD(pin)) & ~RP1_PAD_OD, hw->gpio + RP1_PAD(pin));
		PIHW_WRITE((PIHW_READ(hw->gpio + RP1_CTRL(pin)) & ~RP1_CTRL_MASK) | rp1,
				hw->gpio + RP1_CTRL(pin));
	} else {
		int reg = pin / 10 * 4, shift = pin % 10 * 3;

		PIHW_WRITE((PIHW_READ(hw->gpio + reg) & ~(7u << shift)) | (bcm << shift),
				hw->gpio + reg);
	}
}

static inline void pi_gpio_output(const struct pi_hw *hw, int pin)
{
	if (hw->soc->rp1)
		PIHW_WRITE(1u << pin, hw->gpio + RP1_RIO_OE + RP1_SET);
	pi_gpio_function(hw, pin, 1, RP1_FUNC_RIO);
}

/* Output freq Hz on GPIO4. The divider only changes while the clock is stopped. */
static inline void pi_clock_start(const struct pi_hw *hw, unsigned int freq)
{
	unsigned int osc = hw->soc->osc;
	unsigned int whole = osc / freq, rest = osc % freq;
	int i;

	if (hw->soc->rp1) {
		unsigned int ctl = PIHW_READ(hw->clock + RP1_GP0_CTRL)
				& ~(RP1_CLK_ENABLE | RP1_CLK_AUXSRC);

		PIHW_WRITE(ctl, hw->clock + RP1_GP0_CTRL);
		PIHW_DELAY_US(10);
		PIHW_WRITE(whole, hw->clock + RP1_GP0_INT);
		PIHW_WRITE((unsigned int) PIHW_DIV64((unsigned long long) rest << 16, freq) << 16,
				hw->clock + RP1_GP0_FRAC);
		PIHW_WRITE(ctl | RP1_CLK_ENABLE, hw->clock + RP1_GP0_CTRL);
		PIHW_WRITE(PIHW_READ(hw->clock + RP1_GPCLK_OE) | 1u, hw->clock + RP1_GPCLK_OE);
	} else {
		unsigned int ctl = BCM_CM_PASSWORD | BCM_CM_MASH_1 | BCM_CM_SRC_OSC;

		PIHW_WRITE(BCM_CM_PASSWORD | (PIHW_READ(hw->clock + BCM_GP0CTL) & 0x60fu),
				hw->clock + BCM_GP0CTL);
		for (i = 0; i < 1000 && (PIHW_READ(hw->clock + BCM_GP0CTL) & BCM_CM_BUSY); i++)
			PIHW_DELAY_US(1);
		PIHW_WRITE(BCM_CM_PASSWORD | (whole << 12)
				| (unsigned int) PIHW_DIV64((unsigned long long) rest << 12, freq),
				hw->clock + BCM_GP0DIV);
		PIHW_WRITE(ctl, hw->clock + BCM_GP0CTL);
		PIHW_DELAY_US(10);
		PIHW_WRITE(ctl | BCM_CM_ENABLE, hw->clock + BCM_GP0CTL);
	}
	pi_gpio_function(hw, PIHW_CLK_PIN, 4, RP1_FUNC_GPCLK);
}

/* ---- SID bus ---- */

#define SID_REGISTERS	25	/* writable registers */
#define SID_CS_LOW_US	2	/* must span a whole SID clock cycle, about 1us */
#define SID_RESET_US	20	/* at least 10 cycles */

struct sid_pins {
	int data[8];
	int addr[5];
	int cs;
	int res;
};

/* Original board and Rev b: RESET is tied to VCC */
static const struct sid_pins sid_pins_b =
	{ {11, 9, 10, 22, 27, 17, 3, 2}, {23, 24, 25, 8, 7}, 18, PIHW_NO_PIN };
static const struct sid_pins sid_pins_d =
	{ {11, 9, 10, 24, 22, 27, 17, 15}, {8, 25, 23, 18, 14}, 3, 2 };

#define SID_HAT_PRODUCT	"SidPi"
#define SID_HAT_VER_D	0x000d

/* The board revision, from the product and product_ver that the Pi firmware
 * read from the HAT ID EEPROM (see hat/sidpi_eeprom.txt), NULL if missing.
 * Boards before Rev d have no EEPROM, so without a SidPi ID it is 'b'.
 * Returns 0 for a SidPi of unknown revision. */
static inline char sid_board_from_hat(const char *product, const char *ver)
{
	unsigned int v = 0;

	if (!product || strcmp(product, SID_HAT_PRODUCT) != 0)
		return 'b';
	if (!ver || ver[0] != '0' || (ver[1] != 'x' && ver[1] != 'X') || !ver[2])
		return 0;
	for (ver += 2; *ver; ver++) {
		if (v > 0xfff)
			return 0;	/* versions are 16 bits */
		if (*ver >= '0' && *ver <= '9')
			v = v * 16 + (*ver - '0');
		else if ((*ver | 0x20) >= 'a' && (*ver | 0x20) <= 'f')
			v = v * 16 + ((*ver | 0x20) - 'a' + 10);
		else
			return 0;
	}
	return v == SID_HAT_VER_D ? 'd' : 0;
}

static inline unsigned int sid_bus_bits(const struct sid_pins *pins, int reg, int val)
{
	unsigned int bits = 0;
	int i;

	for (i = 0; i < 8; i++)
		if (val & (1 << i))
			bits |= 1u << pins->data[i];
	for (i = 0; i < 5; i++)
		if (reg & (1 << i))
			bits |= 1u << pins->addr[i];
	return bits;
}

static inline void sid_bus_write(const struct pi_hw *hw, const struct sid_pins *pins, int reg, int val)
{
	unsigned int high = sid_bus_bits(pins, reg, val);

	pi_gpio_set(hw, high);
	pi_gpio_clear(hw, sid_bus_bits(pins, 0x1f, 0xff) & ~high);
	pi_gpio_clear(hw, 1u << pins->cs);
	pi_gpio_sync(hw);
	PIHW_DELAY_US(SID_CS_LOW_US);
	pi_gpio_set(hw, 1u << pins->cs);
	pi_gpio_sync(hw);
}

static inline void sid_bus_reset(const struct pi_hw *hw, const struct sid_pins *pins)
{
	int i;

	if (pins->res != PIHW_NO_PIN) {
		pi_gpio_clear(hw, 1u << pins->res);
		pi_gpio_sync(hw);
		PIHW_DELAY_US(SID_RESET_US);
		pi_gpio_set(hw, 1u << pins->res);
		pi_gpio_sync(hw);
		PIHW_DELAY_US(SID_RESET_US);
	}
	/* Boards without a reset line rely on this */
	for (i = 0; i < SID_REGISTERS; i++)
		sid_bus_write(hw, pins, i, 0);
}

static inline void sid_bus_init(const struct pi_hw *hw, const struct sid_pins *pins, unsigned int freq)
{
	int i;

	/* Set the levels first so the SID is not selected as the pins switch over */
	pi_gpio_set(hw, 1u << pins->cs);
	if (pins->res != PIHW_NO_PIN)
		pi_gpio_clear(hw, 1u << pins->res);

	pi_gpio_output(hw, pins->cs);
	if (pins->res != PIHW_NO_PIN)
		pi_gpio_output(hw, pins->res);
	for (i = 0; i < 8; i++)
		pi_gpio_output(hw, pins->data[i]);
	for (i = 0; i < 5; i++)
		pi_gpio_output(hw, pins->addr[i]);

	pi_clock_start(hw, freq);
	sid_bus_reset(hw, pins);
}

#endif /* PIHW_H_ */
