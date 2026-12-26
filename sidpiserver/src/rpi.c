/*
 * rpi.c
 *
 *  Created on: 12 Jan 2014
 *      Author: jamie
 */

#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include "rpi.h"

void spin_us(int us) {
	struct timespec start, now;

	clock_gettime(CLOCK_MONOTONIC, &start);
	do {
		clock_gettime(CLOCK_MONOTONIC, &now);
	} while ((now.tv_sec - start.tv_sec) * 1000000000LL + now.tv_nsec - start.tv_nsec <= us * 1000LL);
}

// The device tree lists the names this machine is compatible with, each ending in a 0 byte
static const struct pi_soc *detect_soc(void) {
	char names[512];
	size_t len, pos, i;
	FILE *f = fopen("/proc/device-tree/compatible", "rb");

	if (f == NULL)
		return NULL;
	len = fread(names, 1, sizeof names - 1, f);
	fclose(f);
	names[len] = 0;

	for (pos = 0; pos < len; pos += strlen(names + pos) + 1)
		for (i = 0; i < PI_SOC_COUNT; i++)
			if (strcmp(names + pos, pi_socs[i].compatible) == 0)
				return &pi_socs[i];
	return NULL;
}

// Returns buf, or NULL if there is no such property
static const char *read_property(const char *dir, const char *name, char *buf, size_t size) {
	char path[256];
	size_t len;
	FILE *f;

	snprintf(path, sizeof path, "%s/%s", dir, name);
	f = fopen(path, "rb");
	if (f == NULL)
		return NULL;
	len = fread(buf, 1, size - 1, f);
	fclose(f);
	buf[len] = 0;
	return buf;
}

char rpi_detect_board(const char *hatDir) {
	char product[256], ver[32];

	return sid_board_from_hat(read_property(hatDir, "product", product, sizeof product),
			read_property(hatDir, "product_ver", ver, sizeof ver));
}

static unsigned char *map(int fd, unsigned long long phys, unsigned int size) {
	unsigned int extra = phys % sysconf(_SC_PAGESIZE);
	void *p = mmap(NULL, size + extra, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t) (phys - extra));

	if (p == MAP_FAILED) {
		perror("mmap /dev/mem");
		return NULL;
	}
	return (unsigned char *) p + extra;
}

int rpi_open(struct pi_hw *hw) {
	int fd;

	hw->soc = detect_soc();
	if (hw->soc == NULL) {
		fprintf(stderr, "This does not look like a supported Raspberry Pi\n");
		return -1;
	}
	printf("Detected %s\n", hw->soc->name);

	fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (fd < 0) {
		perror("Failed to open /dev/mem, try running as root");
		return -1;
	}
	hw->gpio = map(fd, hw->soc->gpio_phys, hw->soc->gpio_size);
	hw->clock = map(fd, hw->soc->clock_phys, hw->soc->clock_size);
	close(fd);
	return hw->gpio == NULL || hw->clock == NULL ? -1 : 0;
}
