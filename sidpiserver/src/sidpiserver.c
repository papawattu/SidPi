/*
 ** SidPi Server
 */

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <signal.h>

#include "sidpiserver.h"
#include "rpi.h"
#include "sidrunnerthread.h"
#include "../../common/pihw_clocks.h"

static unsigned char dataRead[DATA_READ_SIZE];
static unsigned char dataWrite[DATA_WRITE_SIZE];

static volatile sig_atomic_t stopping = 0;
static volatile sig_atomic_t listenfd = -1, clientfd = -1;

// Wakes the main thread from accept() or recv(), which then shuts down
static void stop_handler(int signum) {
	int saved = errno;
	(void) signum;
	stopping = 1;
	if (listenfd != -1)
		shutdown(listenfd, SHUT_RDWR);
	if (clientfd != -1)
		shutdown(clientfd, SHUT_RDWR);
	errno = saved;
}

// get sockaddr, IPv4 or IPv6:
static void *get_in_addr(struct sockaddr *sa) {
	if (sa->sa_family == AF_INET) {
		return &(((struct sockaddr_in*) sa)->sin_addr);
	}
	return &(((struct sockaddr_in6*) sa)->sin6_addr);
}

static int invalidCommand(const char *errMsg) {
	fprintf(stderr, "invalid command: %s\n", errMsg);
	return -1;
}

// Handle one complete packet. Returns the length of the reply in dataWrite,
// or -1 if the packet is malformed.
static int processPacket(const unsigned char *packet, int dataLength) {
	const unsigned char *data = packet + HEADER_SIZE;
	int pos = 0;

	switch (packet[0]) {
	case FLUSH:
		if (dataLength != 0)
			return invalidCommand("FLUSH needs no data");
		sidFlush();
		dataWrite[pos++] = OK;
		break;

	case TRY_SET_SID_COUNT:
		if (dataLength != 0)
			return invalidCommand("TRY_SET_SID_COUNT needs no data");
		dataWrite[pos++] = OK;
		break;

	case MUTE:
		if (dataLength != 2)
			return invalidCommand("MUTE needs 2 bytes (voice and channel to mute)");
		dataWrite[pos++] = OK;
		break;

	case TRY_RESET:
		if (dataLength != 1)
			return invalidCommand("RESET needs 1 byte (volume after reset)");
		sidReset(data[0]);
		dataWrite[pos++] = OK;
		break;

		/* SID command queuing section. */
	case TRY_DELAY:
		if (dataLength != 2)
			return invalidCommand("TRY_DELAY needs 2 bytes (16-bit delay value)");
		if (!canBufferAccept(4)) {
			dataWrite[pos++] = BUSY;
			break;
		}
		sidDelay((data[0] << 8) | data[1]);
		dataWrite[pos++] = OK;
		break;

	case TRY_WRITE:
		if (dataLength < 4 || (dataLength % 4) != 0)
			return invalidCommand("TRY_WRITE needs 4*n bytes, with n >= 1 (hardsid protocol)");
		if (dataLength > BUFFER_SIZE) {	// would be BUSY forever
			dataWrite[pos++] = ERR;
			break;
		}
		if (!canBufferAccept(dataLength)) {
			dataWrite[pos++] = BUSY;
			break;
		}
		sidWrite(data, dataLength);
		dataWrite[pos++] = OK;
		break;

	case TRY_READ:
		if (dataLength < 3 || (dataLength - 3) % 4 != 0)
			return invalidCommand(
					"READ needs 4*n+3 bytes (4*n hardsid protocol + 16-bit delay + register to read)");
		dataLength -= 3;
		if (dataLength + 4 > BUFFER_SIZE) {	// would be BUSY forever
			dataWrite[pos++] = ERR;
			break;
		}
		if (!canBufferAccept(dataLength + 4)) {
			dataWrite[pos++] = BUSY;
			break;
		}
		// The SID cannot be read as its R/W pin is grounded, so the value is
		// always 0. The writes before it and the delay still have to be played.
		if (dataLength > 0)
			sidWrite(data, dataLength);
		sidDelay((data[dataLength] << 8) | data[dataLength + 1]);
		dataWrite[pos++] = READ;
		dataWrite[pos++] = 0;
		break;

		/* Metadata section */
	case GET_VERSION:
		if (dataLength != 0)
			return invalidCommand("GET_VERSION needs no data");
		dataWrite[pos++] = VERSION;
		dataWrite[pos++] = SID_NETWORK_PROTOCOL_VERSION;
		break;

	case GET_CONFIG_COUNT:
		if (dataLength != 0)
			return invalidCommand("GET_COUNT needs no data");
		dataWrite[pos++] = COUNT;
		dataWrite[pos++] = 1;
		break;

	case GET_CONFIG_INFO:
		if (dataLength != 0)
			return invalidCommand("GET_INFO needs no data");
		dataWrite[pos++] = INFO;
		dataWrite[pos++] = 0;
		memcpy(dataWrite + pos, SID_PI, sizeof SID_PI);
		pos += sizeof SID_PI;
		dataWrite[pos++] = 0;
		break;

		/* Accepted but not implemented */
	case TRY_SET_SAMPLING:
	case SET_SID_POSITION:
	case SET_SID_LEVEL:
	case TRY_SET_SID_MODEL:
		if (dataLength != 1)
			return invalidCommand("setting needs 1 byte");
		dataWrite[pos++] = OK;
		break;

	case TRY_SET_CLOCKING:
		if (dataLength != 1)
			return invalidCommand("SET_CLOCKING needs 1 byte (0=PAL, 1=NTSC)");
		sidSetClock(data[0] == 0 ? SID_CLOCK_PAL : SID_CLOCK_NTSC);
		dataWrite[pos++] = OK;
		break;

	default:
		fprintf(stderr, "unsupported command %d\n", packet[0]);
		dataWrite[pos++] = ERR;
	}
	return pos;
}

static int sendAll(int fd, const unsigned char *buf, int len) {
	while (len > 0) {
		ssize_t n = send(fd, buf, len, MSG_NOSIGNAL);
		if (n == -1) {
			if (errno == EINTR)
				continue;
			perror("send failed");
			return -1;
		}
		buf += n;
		len -= n;
	}
	return 0;
}

// TCP is a stream: a read may hold part of a packet, or several
static void serveClient(int fd) {
	int have = 0;

	while (!stopping) {
		int pos = 0;
		ssize_t n = recv(fd, dataRead + have, sizeof dataRead - have, 0);

		if (n == -1 && errno == EINTR)
			continue;
		if (n == -1)
			perror("recv");
		if (n <= 0)
			return;
		have += n;

		while (have - pos >= HEADER_SIZE) {
			int dataLength = (dataRead[pos + 2] << 8) | dataRead[pos + 3];
			int reply;

			if (have - pos < HEADER_SIZE + dataLength)
				break;
			reply = processPacket(dataRead + pos, dataLength);
			if (reply == -1 || sendAll(fd, dataWrite, reply) == -1)
				return;
			pos += HEADER_SIZE + dataLength;
		}
		have -= pos;
		memmove(dataRead, dataRead + pos, have);
	}
}

static void usage(const char *name) {
	fprintf(stderr, "Usage: %s [-b b|d] [-c pal|ntsc] [-n]\n"
			"  -b  board revision: b (also the original board) or d. Default: from the HAT ID, else b\n"
			"  -c  SID clock until the client chooses one: pal (50Hz, default) or ntsc (60Hz)\n"
			"  -n  dry run: print SID writes instead of using the hardware\n", name);
}

int main(int argc, char *argv[]) {
	struct addrinfo hints, *servinfo, *p;
	struct sockaddr_storage their_addr; // connector's address information
	socklen_t sin_size;
	struct sigaction sa;
	int yes = 1;
	char s[INET6_ADDRSTRLEN];
	int rv, opt, dryRun = 0;
	char board = 0;
	int clock = SID_CLOCK_PAL;

	while ((opt = getopt(argc, argv, "b:c:n")) != -1) {
		if (opt == 'n') {
			dryRun = 1;
		} else if (opt == 'b' && (strcmp(optarg, "b") == 0 || strcmp(optarg, "d") == 0)) {
			board = optarg[0];
		} else if (opt == 'c' && strcmp(optarg, "pal") == 0) {
			clock = SID_CLOCK_PAL;
		} else if (opt == 'c' && strcmp(optarg, "ntsc") == 0) {
			clock = SID_CLOCK_NTSC;
		} else {
			usage(argv[0]);
			return 1;
		}
	}

	if (board == 0) {
		board = rpi_detect_board(RPI_HAT_DIR);
		if (board == 0) {
			fprintf(stderr, "Unknown SidPi revision in the HAT ID, use -b b or -b d\n");
			return 1;
		}
	}

	// The kernel module drives the same pins
	if (!dryRun && access("/dev/sid", F_OK) == 0) {
		fprintf(stderr, "The sidpi kernel module is loaded, run rmmod sidpi first\n");
		return 1;
	}

	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE; // use my IP

	if ((rv = getaddrinfo(NULL, PORT, &hints, &servinfo)) != 0) {
		fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rv));
		return 1;
	}

	// loop through all the results and bind to the first we can
	for (p = servinfo; p != NULL; p = p->ai_next) {
		if ((listenfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol))
				== -1) {
			perror("server: socket");
			continue;
		}

		if (setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(int))
				== -1) {
			perror("setsockopt");
			exit(1);
		}

		if (bind(listenfd, p->ai_addr, p->ai_addrlen) == -1) {
			close(listenfd);
			perror("server: bind");
			continue;
		}

		break;
	}

	if (p == NULL) {
		fprintf(stderr, "server: failed to bind\n");
		return 2;
	}

	freeaddrinfo(servinfo); // all done with this structure

	if (listen(listenfd, BACKLOG) == -1) {
		perror("listen");
		exit(1);
	}

	memset(&sa, 0, sizeof sa);
	sa.sa_handler = stop_handler;
	sigemptyset(&sa.sa_mask);
	if (sigaction(SIGINT, &sa, NULL) == -1 || sigaction(SIGTERM, &sa, NULL) == -1) {
		perror("sigaction");
		exit(1);
	}

	if (setupSid(board, clock, dryRun) == -1)
		return 1;

	printf("server: board rev %c, waiting for connections...\n", board);
	fflush(stdout);

	while (!stopping) {  // main accept() loop
		int fd;

		sin_size = sizeof their_addr;
		fd = accept(listenfd, (struct sockaddr *) &their_addr, &sin_size);
		if (fd == -1) {
			if (!stopping && errno != EINTR) {
				perror("accept");
				sleep(1);
			}
			continue;
		}
		clientfd = fd;

		inet_ntop(their_addr.ss_family,
				get_in_addr((struct sockaddr *) &their_addr), s, sizeof s);
		printf("server: got connection from %s\n", s);
		fflush(stdout);

		serveClient(fd);

		clientfd = -1;
		close(fd);
		printf("server: connection closed\n");
		fflush(stdout);
	}

	shutdownSid();
	close(listenfd);
	return 0;
}
