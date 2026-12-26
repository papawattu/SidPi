/*
 * rpi.h
 *
 *  Created on: 12 Jan 2014
 *      Author: jamie
 */

#ifndef RPI_H_
#define RPI_H_

#include <stdint.h>

/* Busy waits, as sleeps are far too coarse for bus timing */
void spin_us(int us);

#define PIHW_IOMEM
#define PIHW_READ(addr)		(*(volatile uint32_t *) (addr))
#define PIHW_WRITE(value, addr)	(*(volatile uint32_t *) (addr) = (value))
#define PIHW_DELAY_US(us)	spin_us(us)
#define PIHW_DIV64(a, b)	((a) / (b))
#include "../../common/pihw.h"

/* Detect the Pi model and map its registers. Returns 0, or -1 on failure. */
int rpi_open(struct pi_hw *hw);

#endif /* RPI_H_ */
