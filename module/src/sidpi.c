/*
 *  sidpi.c: MOS 6581 SID driver for Raspberry Pi
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/version.h>
#include <linux/fs.h>
#include <linux/compat.h>
#include <linux/device.h>
#include <linux/init.h>
#include <linux/delay.h>
#include <linux/cpumask.h>
#include <linux/err.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/proc_fs.h>	/* Necessary because we use the proc fs */
#include <linux/seq_file.h>
#include <linux/sched.h>
#include <linux/mutex.h>
#include <linux/kfifo.h>
#include <linux/kthread.h>
#include <linux/of.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#include "sidpi.h"

#define PIHW_IOMEM		__iomem
#define PIHW_READ(addr)		ioread32(addr)
#define PIHW_WRITE(value, addr)	iowrite32(value, addr)
#define PIHW_DELAY_US(us)	udelay(us)
#define PIHW_DIV64(a, b)	div_u64(a, b)
#include "../../common/pihw.h"

#define CLASS_NAME "sid"
#define PROC_FS_NAME "sidpi"
#define SIDPI_VERSION 2
#define DEVICE_NAME "sid"	/* Dev name as it appears in /proc/devices   */
#define SID_FIFO_COMMANDS 2048	/* must be a power of 2 */
#define DELAY_REG 0xff		/* "register" of a command that is only a delay */
#define MAX_LATE_US 50000	/* further behind than this: restart the timeline */

/* A queued write, laid out as in the hardsid protocol */
struct sid_command {
	u8 value;
	u8 reg;
	u8 delay_low;		/* SID cycles after the previous command */
	u8 delay_high;
};

static char *board = "auto";
static char *clock = "pal";
static int speedfix = 0;

static struct pi_hw hw;
static const struct sid_pins *pins;
static char board_rev;
static unsigned int sid_hz;

static DECLARE_WAIT_QUEUE_HEAD(queueReader);
static DECLARE_WAIT_QUEUE_HEAD(queueWriter);

static DEFINE_KFIFO(sid_fifo, struct sid_command, SID_FIFO_COMMANDS);
static DEFINE_SPINLOCK(fifo_lock);	/* guards sid_fifo and everything below */
static unsigned int generation;		/* changes when the queue is dropped */
static unsigned int openers;
static bool silence_pending;		/* reset the SID once the queue is empty */
static bool reset_pending;
static u8 reset_volume;

static DEFINE_MUTEX(write_mutex);	/* keeps each write() in one piece */

static struct task_struct *sid_task;
static struct class *sid_class;
static int sid_major;

/* Forget everything queued. The caller holds fifo_lock, and wakes queueWriter after. */
static void drop_queue(void)
{
	kfifo_reset(&sid_fifo);
	generation++;
}

/* Queue one command, waiting for space */
static int queue_command(const struct sid_command *cmd)
{
	int queued, err;

	for (;;) {
		err = wait_event_interruptible(queueWriter, !kfifo_is_full(&sid_fifo));
		if (err)
			return err;

		spin_lock(&fifo_lock);
		queued = kfifo_put(&sid_fifo, *cmd);
		spin_unlock(&fifo_lock);
		if (queued) {
			wake_up_interruptible(&queueReader);
			return 0;
		}
	}
}

/* Queue a delay in SID cycles. Longer ones are sent as several by the client. */
static int queue_delay(unsigned int cycles)
{
	struct sid_command cmd = {
		.reg = DELAY_REG,
		.delay_low = cycles & 0xff,
		.delay_high = (cycles >> 8) & 0xff,
	};
	int err = mutex_lock_interruptible(&write_mutex);

	if (err)
		return err;
	err = queue_command(&cmd);
	mutex_unlock(&write_mutex);
	return err;
}

static int sid_proc_show(struct seq_file *m, void *v) {
	seq_printf(m, "SIDPi module version %d by Jamie Nuttall\n", SIDPI_VERSION);
	seq_printf(m, "Pi Type is : %s\n", hw.soc->name);
	seq_printf(m, "Board : rev %c (%s)\n", board_rev,
			strcmp(board, "auto") == 0 ? "automatic" : "set by board=");
	seq_printf(m, "SID clock : %u Hz (%s)\n", sid_hz, clock);
	seq_printf(m, "Speed fix is %s\n", (speedfix == 1 ? "On" : "Off"));
	return 0;
}
static int sid_proc_open(struct inode *inode, struct file *file) {
	return single_open(file, sid_proc_show, NULL);
}
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 6, 0)
static const struct proc_ops sid_proc_fops = {
	.proc_open = sid_proc_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};
#else
static const struct file_operations sid_proc_fops = {
	.owner = THIS_MODULE,
	.open = sid_proc_open,
	.read = seq_read,
	.llseek = seq_lseek,
	.release = single_release,
};
#endif

/* Sleep until the deadline. Wakes early if the module is unloading. */
static void wait_until(ktime_t deadline)
{
	while (!kthread_should_stop() && ktime_compare(ktime_get(), deadline) < 0) {
		set_current_state(TASK_INTERRUPTIBLE);
		if (kthread_should_stop()) {
			__set_current_state(TASK_RUNNING);
			break;
		}
		schedule_hrtimeout(&deadline, HRTIMER_MODE_ABS);
	}
}

/* Everything that drives the SID bus happens on this thread */
static int sid_thread(void *data)
{
	ktime_t deadline = ktime_get();

	while (!kthread_should_stop()) {
		struct sid_command cmd;
		unsigned int cycles, gen;
		bool got, reset;
		u8 volume;

		wait_event_interruptible(queueReader, kthread_should_stop() ||
				READ_ONCE(reset_pending) || READ_ONCE(silence_pending) ||
				!kfifo_is_empty(&sid_fifo));

		spin_lock(&fifo_lock);
		reset = reset_pending;
		reset_pending = false;
		volume = reset_volume;
		got = !reset && kfifo_get(&sid_fifo, &cmd);
		if (!reset && !got && silence_pending) {
			silence_pending = false;
			reset = true;
			volume = 0;
		}
		gen = generation;
		spin_unlock(&fifo_lock);

		if (reset) {
			sid_bus_reset(&hw, pins);
			sid_bus_write(&hw, pins, 0x18, volume & 0x0f);
			continue;
		}
		if (!got)
			continue;
		wake_up_interruptible(&queueWriter);

		cycles = cmd.delay_high << 8 | cmd.delay_low;
		if (speedfix == 1)
			/* Legacy correction from the original driver, which kept no
			 * exact timeline. Deadlines here are computed from sid_hz,
			 * so this is only for old habits and old tunes. */
			cycles += (cycles * 17) / 100;

		/* Deadlines are absolute, so lateness does not add up */
		if (ktime_us_delta(ktime_get(), deadline) > MAX_LATE_US)
			deadline = ktime_get();
		deadline = ktime_add_ns(deadline, div_u64((u64) cycles * NSEC_PER_SEC, sid_hz));
		wait_until(deadline);

		if (cmd.reg < 32 && gen == READ_ONCE(generation) && !kthread_should_stop())
			sid_bus_write(&hw, pins, cmd.reg, cmd.value);
	}
	return 0;
}

static int device_open(struct inode *inode, struct file *file)
{
	spin_lock(&fifo_lock);
	openers++;
	silence_pending = false;
	spin_unlock(&fifo_lock);
	return 0;
}

/*
 * Silence the SID when the last program closes it, or its last notes would play
 * for ever. One that closes normally has its queue played first. One that was
 * killed is cut off, as whoever killed it wants it to stop.
 */
static int device_release(struct inode *inode, struct file *file)
{
	bool killed = (current->flags & PF_EXITING) && (current->exit_code & 0x7f);

	spin_lock(&fifo_lock);
	if (--openers == 0) {
		if (killed)
			drop_queue();
		silence_pending = true;
	}
	spin_unlock(&fifo_lock);
	wake_up_interruptible(&queueReader);
	return 0;
}

static ssize_t device_write(struct file *file, const char __user *user, size_t size, loff_t *pos)
{
	struct sid_command cmd;
	size_t done;
	int err;

	if (size == 0 || size % sizeof cmd != 0)
		return -EINVAL;

	err = mutex_lock_interruptible(&write_mutex);
	if (err)
		return err;
	for (done = 0; done < size; done += sizeof cmd) {
		if (copy_from_user(&cmd, user + done, sizeof cmd)) {
			err = -EFAULT;
			break;
		}
		err = queue_command(&cmd);
		if (err)
			break;
	}
	mutex_unlock(&write_mutex);

	return done > 0 ? done : err;
}

static long sid_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int __user *argp = (int __user *) arg;
	int packet, err;

	switch (cmd) {
	case SID_IOCTL_RESET:
		spin_lock(&fifo_lock);
		drop_queue();
		reset_volume = arg;
		reset_pending = true;
		spin_unlock(&fifo_lock);
		wake_up_interruptible(&queueReader);
		wake_up_interruptible(&queueWriter);
		return 0;

	case SID_IOCTL_FLUSH:
		spin_lock(&fifo_lock);
		drop_queue();
		spin_unlock(&fifo_lock);
		wake_up_interruptible(&queueWriter);
		return 0;

	case SID_IOCTL_FIFOSIZE:
		return put_user((int) (SID_FIFO_COMMANDS * sizeof(struct sid_command)), argp);

	case SID_IOCTL_FIFOFREE: {
		unsigned int avail;

		spin_lock(&fifo_lock);
		avail = kfifo_avail(&sid_fifo);
		spin_unlock(&fifo_lock);
		return put_user((int) (avail * sizeof(struct sid_command)), argp);
	}

	case SID_IOCTL_DELAY:
		return queue_delay(arg);

	/* The packet is delay << 16 | register << 8, and the value read replaces
	 * it. The SID cannot be read as its R/W pin is grounded, so that is 0, but
	 * the delay still counts towards the next write. */
	case SID_IOCTL_READ:
		if (get_user(packet, argp))
			return -EFAULT;
		err = queue_delay((unsigned int) packet >> 16);
		return err ? err : put_user(0, argp);

	/* There is no way to tell, so always 6581 (0) */
	case SID_IOCTL_SIDTYPE:
	case SID_IOCTL_CARDTYPE:
		return put_user(0, argp);

	/* Accepted but not implemented */
	case SID_IOCTL_MUTE:
	case SID_IOCTL_NOFILTER:
		return 0;
	}
	return -ENOTTY;
}

#ifdef CONFIG_COMPAT
/* 32-bit programs on a 64-bit kernel */
static long sid_compat_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	/* The only number that differs: it was defined with the size of a pointer */
	if (cmd == _IOWR('S', 9, compat_uptr_t))
		cmd = SID_IOCTL_READ;
	return sid_ioctl(file, cmd, (unsigned long) compat_ptr(arg));
}
#endif

static const struct file_operations fops = {
	.owner = THIS_MODULE,
	.open = device_open,
	.release = device_release,
	.write = device_write,
	.unlocked_ioctl = sid_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = sid_compat_ioctl,
#endif
};

/* The Pi firmware puts the contents of the HAT ID EEPROM in /hat */
static char __init detect_board(void)
{
	struct device_node *hat = of_find_node_by_path("/hat");
	const char *product = NULL, *ver = NULL;
	char rev;

	if (hat) {
		of_property_read_string(hat, "product", &product);
		of_property_read_string(hat, "product_ver", &ver);
	}
	rev = sid_board_from_hat(product, ver);
	of_node_put(hat);
	return rev;
}

/*
 * This function is called when the module is loaded
 */
static int __init _sid_init_module(void)
{
	struct device *device;
	int retval, i;

	if (strcmp(board, "auto") == 0) {
		board_rev = detect_board();
		if (!board_rev) {
			printk(KERN_ERR SIDPILOG "Unknown SidPi revision in the HAT ID, set board=b or board=d\n");
			return -ENODEV;
		}
	} else if (strcmp(board, "b") == 0 || strcmp(board, "d") == 0) {
		board_rev = board[0];
	} else {
		printk(KERN_ERR SIDPILOG "board must be auto, b or d\n");
		return -EINVAL;
	}
	pins = board_rev == 'd' ? &sid_pins_d : &sid_pins_b;
	if (strcmp(clock, "pal") == 0) {
		sid_hz = SID_CLOCK_PAL;
	} else if (strcmp(clock, "ntsc") == 0) {
		sid_hz = SID_CLOCK_NTSC;
	} else {
		printk(KERN_ERR SIDPILOG "clock must be pal or ntsc\n");
		return -EINVAL;
	}

	for (i = 0; i < PI_SOC_COUNT && hw.soc == NULL; i++)
		if (of_machine_is_compatible(pi_socs[i].compatible))
			hw.soc = &pi_socs[i];
	if (hw.soc == NULL) {
		printk(KERN_ERR SIDPILOG "Not a supported Raspberry Pi\n");
		return -ENODEV;
	}

	/* The kernel's own GPIO and clock drivers have already claimed these
	 * regions, so they are mapped without requesting them. */
	hw.gpio = ioremap(hw.soc->gpio_phys, hw.soc->gpio_size);
	if (!hw.gpio)
		return -ENOMEM;
	hw.clock = ioremap(hw.soc->clock_phys, hw.soc->clock_size);
	if (!hw.clock) {
		retval = -ENOMEM;
		goto unmap_gpio;
	}
	sid_bus_init(&hw, pins, sid_hz);

	sid_task = kthread_run(sid_thread, NULL, "sid_thread");
	if (IS_ERR(sid_task)) {
		retval = PTR_ERR(sid_task);
		goto unmap_clock;
	}
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 9, 0)
	sched_set_fifo(sid_task);
#endif
	/* Interrupts mostly go to the first core, so use the last */
	if (num_online_cpus() > 1 &&
			set_cpus_allowed_ptr(sid_task, cpumask_of(cpumask_last(cpu_online_mask))))
		printk(KERN_WARNING SIDPILOG "Failed to pin the SID thread to a CPU\n");

	sid_major = register_chrdev(0, DEVICE_NAME, &fops);
	if (sid_major < 0) {
		printk(KERN_ERR SIDPILOG "Failed to register device\n");
		retval = sid_major;
		goto stop_thread;
	}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	sid_class = class_create(CLASS_NAME);
#else
	sid_class = class_create(THIS_MODULE, CLASS_NAME);
#endif
	if (IS_ERR(sid_class)) {
		printk(KERN_ERR SIDPILOG "Failed to create class\n");
		retval = PTR_ERR(sid_class);
		goto unregister;
	}

	device = device_create(sid_class, NULL, MKDEV(sid_major, 0), NULL, DEVICE_NAME);
	if (IS_ERR(device)) {
		printk(KERN_ERR SIDPILOG "Failed to create device\n");
		retval = PTR_ERR(device);
		goto destroy_class;
	}

	/* Only informational, so carry on without it */
	if (!proc_create(PROC_FS_NAME, 0, NULL, &sid_proc_fops))
		printk(KERN_WARNING SIDPILOG "Failed to create /proc/" PROC_FS_NAME "\n");

	printk(KERN_INFO SIDPILOG "Module version %d by Jamie Nuttall, %s, board rev %c, %s clock\n",
			SIDPI_VERSION, hw.soc->name, board_rev, clock);
	return 0;

destroy_class:
	class_destroy(sid_class);
unregister:
	unregister_chrdev(sid_major, DEVICE_NAME);
stop_thread:
	kthread_stop(sid_task);
unmap_clock:
	iounmap(hw.clock);
unmap_gpio:
	iounmap(hw.gpio);
	return retval;
}

/*
 * This function is called when the module is unloaded
 */
static void __exit _sid_cleanup_module(void)
{
	remove_proc_entry(PROC_FS_NAME, NULL);
	device_destroy(sid_class, MKDEV(sid_major, 0));
	class_destroy(sid_class);
	unregister_chrdev(sid_major, DEVICE_NAME);

	kthread_stop(sid_task);
	sid_bus_reset(&hw, pins);	/* silence */
	iounmap(hw.clock);
	iounmap(hw.gpio);
	printk(KERN_NOTICE SIDPILOG "SID module unloaded\n");
}

module_init( _sid_init_module);
module_exit( _sid_cleanup_module);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Jamie Nuttall");
MODULE_DESCRIPTION("A MOS 6581 SID driver module using the hardsid protocol.");
module_param(board, charp, 0444);
MODULE_PARM_DESC(board, "Board revision: auto (default, from the HAT ID, else b), b (also the original board) or d");
module_param(clock, charp, 0444);
MODULE_PARM_DESC(clock, "SID clock: pal (50Hz, default) or ntsc (60Hz)");
module_param(speedfix, int, 0444);
MODULE_PARM_DESC(speedfix, "Set to 1 to slow playback by 17%. A legacy correction from the original driver, not the NTSC / PAL clock difference (about 4%); with exact clocks it is normally not needed");
