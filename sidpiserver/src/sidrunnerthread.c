#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "sidrunnerthread.h"
#include "rpi.h"
#include "fifo.h"

#define NSEC 1000000000LL
#define COMMAND_SIZE 4
#define THREAD_STACK (256 * 1024)	/* small, as it is locked in memory */
#define DELAY_REG 0xff			/* queued "register" meaning delay only */

#define SPIN_NS 100000			/* busy wait the last part of a delay */
#define MAX_LATE_NS 50000000LL	/* further behind than this: restart the timeline */
#define START_DELAY_NS 200000000LL	/* play a part filled buffer after this long */

static struct pi_hw hw;
static const struct sid_pins *pins;
static int dry;

/* The lock guards everything below, and access to the SID bus */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t queued;
static FIFO *fifo;
static int playing;			/* 0 while the buffer is filling */
static int64_t fillStart;	/* when the first command was queued */
static int64_t deadline;	/* when the last command was due */
static int sidClock;		/* Hz */
static unsigned int generation;	/* changes when the queue is dropped */

static int sidCpu;			/* core the SID thread runs on */
static char oldGovernor[32];	/* to restore on exit, empty if unchanged */

static int64_t nowNs(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * NSEC + t.tv_nsec;
}

static struct timespec toTimespec(int64_t ns) {
	struct timespec t;
	t.tv_sec = ns / NSEC;
	t.tv_nsec = ns % NSEC;
	return t;
}

/* Sleep for most of the wait, then spin as sleeps can overrun */
static void waitUntil(int64_t when) {
	if (when - nowNs() > SPIN_NS) {
		struct timespec t = toTimespec(when - SPIN_NS);
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL);
	}
	while (nowNs() < when)
		;
}

static void writeSid(int reg, int val) {
	if (dry) {
		printf("%lld write %02x %02x\n", (long long) (nowNs() / 1000), reg, val);
		fflush(stdout);
	} else {
		sid_bus_write(&hw, pins, reg, val);
	}
}

static void dropQueue(void) {
	resetFIFO(fifo);
	playing = 0;
	generation++;
}

static void *sidThread(void *arg) {
	(void) arg;
	pthread_mutex_lock(&lock);

	while (1) {
		int reg, val, cycles;
		unsigned int gen;
		int64_t due, now;

		if (FIFOCount(fifo) < COMMAND_SIZE) {
			pthread_cond_wait(&queued, &lock);
			continue;
		}
		if (!playing) {
			struct timespec t = toTimespec(fillStart + START_DELAY_NS);
			if (nowNs() >= fillStart + START_DELAY_NS)
				playing = 1;
			else
				pthread_cond_timedwait(&queued, &lock, &t);
			continue;
		}

		reg = readFIFO(fifo);
		val = readFIFO(fifo);
		cycles = readFIFO(fifo) << 8;
		cycles |= readFIFO(fifo);
		gen = generation;

		/* Deadlines are absolute, so lateness does not add up */
		now = nowNs();
		if (now - deadline > MAX_LATE_NS)
			deadline = now;
		deadline += cycles * NSEC / sidClock;
		due = deadline;

		pthread_mutex_unlock(&lock);
		waitUntil(due);
		pthread_mutex_lock(&lock);

		if (gen == generation && reg != DELAY_REG)
			writeSid(reg, val);
	}
	return NULL;
}

static FILE *openGovernor(const char *mode) {
	char path[80];

	snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_governor", sidCpu);
	return fopen(path, mode);
}

static int writeGovernor(const char *name) {
	FILE *f = openGovernor("w");
	int ok;

	if (f == NULL)
		return -1;
	ok = fputs(name, f) >= 0;
	return fclose(f) == 0 && ok ? 0 : -1;
}

/* Changing CPU speed stalls the core, so hold it at full speed while running */
static void holdCpuSpeed(void) {
	char name[sizeof oldGovernor] = "";
	FILE *f = openGovernor("r");

	if (f == NULL)
		return;		/* no frequency scaling */
	if (fscanf(f, "%31s", name) != 1)
		name[0] = 0;
	fclose(f);
	if (name[0] == 0 || strcmp(name, "performance") == 0)
		return;
	if (writeGovernor("performance") == 0)
		strcpy(oldGovernor, name);
	else
		perror("cannot select the performance governor");
}

static int startSidThread(void) {
	pthread_t thread;
	pthread_attr_t threadAttr;
	cpu_set_t cpus;
	pthread_condattr_t attr;
	struct sched_param param;
	sigset_t all, old;
	int err;

	pthread_condattr_init(&attr);
	pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
	pthread_cond_init(&queued, &attr);
	pthread_condattr_destroy(&attr);

	/* Leave signals to the main thread */
	sigfillset(&all);
	pthread_sigmask(SIG_SETMASK, &all, &old);
	pthread_attr_init(&threadAttr);
	pthread_attr_setstacksize(&threadAttr, THREAD_STACK);
	err = pthread_create(&thread, &threadAttr, sidThread, NULL);
	pthread_attr_destroy(&threadAttr);
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	if (err != 0) {
		fprintf(stderr, "cannot create SID thread: %s\n", strerror(err));
		return -1;
	}

	/* Interrupts mostly go to the first core, so use the last */
	if (sidCpu > 0) {
		CPU_ZERO(&cpus);
		CPU_SET(sidCpu, &cpus);
		err = pthread_setaffinity_np(thread, sizeof cpus, &cpus);
		if (err != 0)
			fprintf(stderr, "cannot use CPU %d for the SID: %s\n", sidCpu, strerror(err));
	}

	memset(&param, 0, sizeof param);
	param.sched_priority = 50;
	err = pthread_setschedparam(thread, SCHED_FIFO, &param);
	if (err != 0)
		fprintf(stderr, "no real-time priority, timing may suffer: %s\n", strerror(err));

	/* The thread runs until the process exits */
	pthread_detach(thread);
	return 0;
}

int setupSid(char boardRev, int clock, int dryRun) {
	pins = boardRev == 'd' ? &sid_pins_d : &sid_pins_b;
	sidClock = clock;
	dry = dryRun;
	sidCpu = sysconf(_SC_NPROCESSORS_ONLN) - 1;

	fifo = initFIFO(BUFFER_SIZE);
	if (fifo == NULL) {
		fprintf(stderr, "setupSid: failed to initialize FIFO\n");
		return -1;
	}

	if (!dry) {
		if (rpi_open(&hw) == -1)
			return -1;
		sid_bus_init(&hw, pins, sidClock);

		/* Page faults would delay writes */
		if (mlockall(MCL_CURRENT | MCL_FUTURE) == -1)
			perror("cannot lock memory, timing may suffer");
		holdCpuSpeed();
	}

	return startSidThread();
}

void sidSetClock(int clock) {
	pthread_mutex_lock(&lock);
	if (clock != sidClock) {
		sidClock = clock;
		if (dry)
			printf("clock %d\n", clock);
		else
			pi_clock_start(&hw, clock);
	}
	pthread_mutex_unlock(&lock);
}

void shutdownSid(void) {
	sidReset(0);
	if (oldGovernor[0] != 0)
		writeGovernor(oldGovernor);
}

/* Queue commands in network order: delay high, delay low, register, value.
 * One lock and at most one wake-up, however many there are. */
static void enqueue(const unsigned char *data, int length, int isDelay) {
	int i, wake;

	pthread_mutex_lock(&lock);
	wake = FIFOCount(fifo) == 0;
	if (wake)
		fillStart = nowNs();
	for (i = 0; i < length; i += COMMAND_SIZE) {
		writeFIFO(fifo, isDelay ? DELAY_REG : data[i + 2] & 0x1f);
		writeFIFO(fifo, data[i + 3]);
		writeFIFO(fifo, data[i]);
		writeFIFO(fifo, data[i + 1]);
	}
	if (!playing && FIFOCount(fifo) >= FIFOSize(fifo) / 2) {
		playing = 1;
		wake = 1;
	}
	/* Otherwise the thread is busy, or waiting for the buffer to fill */
	if (wake)
		pthread_cond_signal(&queued);
	pthread_mutex_unlock(&lock);
}

void sidWrite(const unsigned char *data, int length) {
	enqueue(data, length, 0);
}

void sidDelay(int cycles) {
	unsigned char data[COMMAND_SIZE] = { (cycles >> 8) & 0xff, cycles & 0xff, 0, 0 };

	enqueue(data, sizeof data, 1);
}

void sidFlush(void) {
	pthread_mutex_lock(&lock);
	dropQueue();
	pthread_mutex_unlock(&lock);
}

void sidReset(int volume) {
	pthread_mutex_lock(&lock);
	dropQueue();
	if (dry)
		printf("reset\n");
	else
		sid_bus_reset(&hw, pins);
	if (volume != 0)
		writeSid(0x18, volume & 0x0f);
	pthread_mutex_unlock(&lock);
}

int canBufferAccept(int bytes) {
	int ok;

	pthread_mutex_lock(&lock);
	ok = FIFOSize(fifo) - FIFOCount(fifo) >= bytes;
	pthread_mutex_unlock(&lock);
	return ok;
}
