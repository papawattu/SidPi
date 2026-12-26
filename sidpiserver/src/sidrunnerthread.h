/*
 * Sidrunnerthread.h
 *
 *  Created on: 12 Jan 2014
 *      Author: Jamie Nuttall
 */

#ifndef SIDRUNNERTHREAD_H_
#define SIDRUNNERTHREAD_H_

#define BUFFER_SIZE 8192	/* bytes, 4 per queued command. Must be a power of 2 */

/* clock is the SID clock in Hz. boardRev is 'b' (also the original board) or 'd'. With dryRun no hardware is
 * touched and SID writes are printed instead. Returns 0, or -1 on failure. */
int setupSid(char boardRev, int clock, int dryRun);

/* Change the SID clock, which also sets the tempo */
void sidSetClock(int clock);

/* Silence the SID */
void shutdownSid(void);

/* Queue register writes, 4 bytes each: 16-bit delay in SID cycles since the
 * previous command (high byte first), register, value */
void sidWrite(const unsigned char *data, int length);

/* Queue a delay */
void sidDelay(int cycles);

/* Drop everything queued */
void sidFlush(void);

/* Drop everything queued, reset the SID and set its volume */
void sidReset(int volume);

/* True if the queue has room for this many bytes of commands */
int canBufferAccept(int bytes);

#endif /* SIDRUNNERTHREAD_H_ */
