CFLAGS ?= -O2
CFLAGS += -Wall -Wextra -std=gnu11 -pthread -D_FILE_OFFSET_BITS=64

SERVER_SRC = src/sidpiserver.c src/sidrunnerthread.c src/fifo.c src/rpi.c
TEST_SRC = src/testsid.c src/serialsid.c src/rpi.c

all: sidpiserver testsid

sidpiserver: $(SERVER_SRC) $(wildcard src/*.h ../common/*.h)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SERVER_SRC)

# Test program for the serial (shift register) interface
testsid: $(TEST_SRC) $(wildcard src/*.h ../common/*.h)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(TEST_SRC)

# Needs no hardware, so it also runs away from a Pi
check: sidpiserver test/test_pihw test/test_hat
	./test/test_pihw
	./test/test_hat
	python3 test/test_server.py ./sidpiserver test/server.log

test/test_pihw: test/test_pihw.c $(wildcard ../common/*.h)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ test/test_pihw.c

test/test_hat: test/test_hat.c src/rpi.c $(wildcard src/*.h ../common/*.h)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ test/test_hat.c src/rpi.c

clean:
	$(RM) sidpiserver testsid test/test_pihw test/test_hat

.PHONY: all check clean
