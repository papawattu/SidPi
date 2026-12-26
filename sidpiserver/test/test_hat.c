/* Board detection from made-up HAT IDs, laid out as in /proc/device-tree/hat */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../src/rpi.h"

static char dir[] = "/tmp/sidpihatXXXXXX";

static void property(const char *name, const char *value) {
	char path[64];
	FILE *f;

	snprintf(path, sizeof path, "%s/%s", dir, name);
	remove(path);
	if (value == NULL)
		return;
	f = fopen(path, "wb");
	if (f == NULL || fwrite(value, 1, strlen(value) + 1, f) != strlen(value) + 1 || fclose(f) != 0) {
		perror(path);
		exit(1);
	}
}

static int check(const char *product, const char *ver, char expected) {
	char got;

	property("product", product);
	property("product_ver", ver);
	got = rpi_detect_board(dir);
	property("product", NULL);
	property("product_ver", NULL);
	if (got == expected)
		return 0;
	fprintf(stderr, "hat: product %s, version %s: got %d, expected %d\n",
			product ? product : "missing", ver ? ver : "missing", got, expected);
	return 1;
}

int main(void) {
	int failed = 0;

	if (mkdtemp(dir) == NULL) {
		perror("mkdtemp");
		return 1;
	}
	failed += check("SidPi", "0x000d", 'd');
	failed += check("SidPi", "0x000D", 'd');
	failed += check(NULL, NULL, 'b');		/* no EEPROM, or a blank one */
	failed += check("Sense HAT", "0x000d", 'b');	/* someone else's HAT */
	failed += check("SidPi 2", "0x000d", 'b');
	failed += check("SidPi", "0x000e", 0);		/* a revision this does not know */
	failed += check("SidPi", "0x10000000d", 0);
	failed += check("SidPi", "0x", 0);
	failed += check("SidPi", "junk", 0);
	failed += check("SidPi", "", 0);
	failed += check("SidPi", NULL, 0);
	rmdir(dir);
	if (rpi_detect_board(dir) != 'b') {
		fprintf(stderr, "hat: no directory should mean rev b\n");
		failed++;
	}
	if (failed == 0)
		printf("hat: ok\n");
	return failed != 0;
}
