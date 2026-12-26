/*
 * sidpi.h
 *
 *  Created on: 12 Jan 2014
 *      Author: jamie
 */

#ifndef __SIDPI_H_
#define __SIDPI_H_

#include <linux/ioctl.h>

#define SID_IOCTL_RESET     _IOW('S', 0, int)
#define SID_IOCTL_FIFOSIZE  _IOR('S', 1, int)
#define SID_IOCTL_FIFOFREE  _IOR('S', 2, int)
#define SID_IOCTL_SIDTYPE   _IOR('S', 3, int)
#define SID_IOCTL_CARDTYPE  _IOR('S', 4, int)
#define SID_IOCTL_MUTE      _IOW('S', 5, int)
#define SID_IOCTL_NOFILTER  _IOW('S', 6, int)
#define SID_IOCTL_FLUSH     _IO ('S', 7)
#define SID_IOCTL_DELAY     _IOW('S', 8, int)
#define SID_IOCTL_READ      _IOWR('S', 9, int*)

#define SIDPILOG "SIDPi : "

#endif /* __SIDPI_H_ */
