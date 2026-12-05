#include <linux/atomic.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/idr.h>
#include <linux/interrupt.h>
#include <linux/kfifo.h>
#include <linux/ktime.h>
#include <linux/miscdevice.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/property.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include <linux/wait.h>

#include "wiegand_decode.h"

#define WG_FIFO_SIZE 1024
#define WG_DEFAULT_TIMEOUT_MS 25
#define WG_MIN_GAP_US 20

#ifndef timer_container_of
#define timer_container_of(var, cb, field) from_timer(var, cb, field)
#endif

struct wg_dev {
	struct device *dev;
	struct gpio_desc *d0;
	struct gpio_desc *d1;
	spinlock_t lock;
	u64 raw;
	unsigned int nbits;
	bool noisy;
	ktime_t last_edge;
	unsigned int frame_timeout_ms;
	struct timer_list frame_timer;
	DECLARE_KFIFO(fifo, char, WG_FIFO_SIZE);
	wait_queue_head_t wq;
	struct mutex read_lock;
	struct miscdevice misc;
	char name[16];
	int id;
	atomic_t ok;
	atomic_t bad_parity;
	atomic_t bad_length;
	atomic_t noise;
	atomic_t dropped;
};

static DEFINE_IDA(wg_ida);

static void wg_edge(struct wg_dev *wg, unsigned int bit)
{
	ktime_t now = ktime_get();
	unsigned long flags;

	spin_lock_irqsave(&wg->lock, flags);
	if (wg->nbits && ktime_us_delta(now, wg->last_edge) < WG_MIN_GAP_US)
		wg->noisy = true;
	wg->last_edge = now;
	if (wg->nbits < WG_MAX_BITS)
		wg->raw = (wg->raw << 1) | bit;
	if (wg->nbits <= WG_MAX_BITS)
		wg->nbits++;
	spin_unlock_irqrestore(&wg->lock, flags);

	mod_timer(&wg->frame_timer, jiffies + msecs_to_jiffies(wg->frame_timeout_ms));
}

static irqreturn_t wg_irq_d0(int irq, void *data)
{
	wg_edge(data, 0);
	return IRQ_HANDLED;
}

static irqreturn_t wg_irq_d1(int irq, void *data)
{
	wg_edge(data, 1);
	return IRQ_HANDLED;
}

static void wg_frame_done(struct timer_list *t)
{
	struct wg_dev *wg = timer_container_of(wg, t, frame_timer);
	struct wg_card card;
	unsigned long flags;
	unsigned int nbits;
	char line[48];
	bool noisy;
	u64 raw;
	int len;

	spin_lock_irqsave(&wg->lock, flags);
	raw = wg->raw;
	nbits = wg->nbits;
	noisy = wg->noisy;
	wg->raw = 0;
	wg->nbits = 0;
	wg->noisy = false;
	spin_unlock_irqrestore(&wg->lock, flags);

	if (noisy) {
		atomic_inc(&wg->noise);
		return;
	}
	switch (wg_decode(raw, nbits, &card)) {
	case WG_ERR_LENGTH:
		atomic_inc(&wg->bad_length);
		dev_dbg(wg->dev, "discarded %u-bit frame\n", nbits);
		return;
	case WG_ERR_PARITY:
		atomic_inc(&wg->bad_parity);
		dev_dbg(wg->dev, "parity error in %u-bit frame\n", nbits);
		return;
	}

	len = scnprintf(line, sizeof(line), "%u %u %llu\n", card.bits, card.facility,
			(unsigned long long)card.number);
	if (kfifo_avail(&wg->fifo) < len) {
		atomic_inc(&wg->dropped);
		return;
	}
	kfifo_in(&wg->fifo, line, len);
	atomic_inc(&wg->ok);
	wake_up_interruptible(&wg->wq);
}

static struct wg_dev *wg_from_file(struct file *file)
{
	return container_of(file->private_data, struct wg_dev, misc);
}

static ssize_t wg_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
	struct wg_dev *wg = wg_from_file(file);
	unsigned int copied;
	int ret;

	if (mutex_lock_interruptible(&wg->read_lock))
		return -ERESTARTSYS;
	while (kfifo_is_empty(&wg->fifo)) {
		mutex_unlock(&wg->read_lock);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(wg->wq, !kfifo_is_empty(&wg->fifo)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&wg->read_lock))
			return -ERESTARTSYS;
	}
	ret = kfifo_to_user(&wg->fifo, buf, count, &copied);
	mutex_unlock(&wg->read_lock);
	return ret ? ret : copied;
}

static __poll_t wg_poll(struct file *file, poll_table *wait)
{
	struct wg_dev *wg = wg_from_file(file);

	poll_wait(file, &wg->wq, wait);
	return kfifo_is_empty(&wg->fifo) ? 0 : EPOLLIN | EPOLLRDNORM;
}

static const struct file_operations wg_fops = {
	.owner = THIS_MODULE,
	.read = wg_read,
	.poll = wg_poll,
	.llseek = noop_llseek,
};

static ssize_t stats_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct miscdevice *misc = dev_get_drvdata(dev);
	struct wg_dev *wg = container_of(misc, struct wg_dev, misc);

	return sysfs_emit(buf, "ok %d\nbad_parity %d\nbad_length %d\nnoise %d\ndropped %d\n",
			  atomic_read(&wg->ok), atomic_read(&wg->bad_parity),
			  atomic_read(&wg->bad_length), atomic_read(&wg->noise),
			  atomic_read(&wg->dropped));
}
static DEVICE_ATTR_RO(stats);

static ssize_t frame_timeout_ms_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct miscdevice *misc = dev_get_drvdata(dev);
	struct wg_dev *wg = container_of(misc, struct wg_dev, misc);

	return sysfs_emit(buf, "%u\n", wg->frame_timeout_ms);
}
static DEVICE_ATTR_RO(frame_timeout_ms);

static struct attribute *wg_attrs[] = {
	&dev_attr_stats.attr,
	&dev_attr_frame_timeout_ms.attr,
	NULL,
};
ATTRIBUTE_GROUPS(wg);

static void wg_stop_timer(void *data)
{
	struct wg_dev *wg = data;

	timer_delete_sync(&wg->frame_timer);
}

static void wg_release_id(void *data)
{
	struct wg_dev *wg = data;

	ida_free(&wg_ida, wg->id);
}

static void wg_unregister(void *data)
{
	struct wg_dev *wg = data;

	misc_deregister(&wg->misc);
}

static int wg_request_irq(struct wg_dev *wg, struct gpio_desc *desc, irq_handler_t handler,
			  const char *line)
{
	int irq = gpiod_to_irq(desc);

	if (irq < 0)
		return dev_err_probe(wg->dev, irq, "%s has no interrupt\n", line);
	return devm_request_irq(wg->dev, irq, handler, IRQF_TRIGGER_FALLING, dev_name(wg->dev), wg);
}

static int wg_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct wg_dev *wg;
	int ret;

	wg = devm_kzalloc(dev, sizeof(*wg), GFP_KERNEL);
	if (!wg)
		return -ENOMEM;
	wg->dev = dev;

	wg->d0 = devm_gpiod_get(dev, "data0", GPIOD_IN);
	if (IS_ERR(wg->d0))
		return dev_err_probe(dev, PTR_ERR(wg->d0), "data0 gpio\n");
	wg->d1 = devm_gpiod_get(dev, "data1", GPIOD_IN);
	if (IS_ERR(wg->d1))
		return dev_err_probe(dev, PTR_ERR(wg->d1), "data1 gpio\n");

	wg->frame_timeout_ms = WG_DEFAULT_TIMEOUT_MS;
	device_property_read_u32(dev, "frame-timeout-ms", &wg->frame_timeout_ms);
	if (wg->frame_timeout_ms < 5 || wg->frame_timeout_ms > 1000)
		return dev_err_probe(dev, -EINVAL, "frame-timeout-ms out of range\n");

	spin_lock_init(&wg->lock);
	mutex_init(&wg->read_lock);
	init_waitqueue_head(&wg->wq);
	INIT_KFIFO(wg->fifo);
	timer_setup(&wg->frame_timer, wg_frame_done, 0);
	ret = devm_add_action_or_reset(dev, wg_stop_timer, wg);
	if (ret)
		return ret;

	ret = wg_request_irq(wg, wg->d0, wg_irq_d0, "data0");
	if (ret)
		return ret;
	ret = wg_request_irq(wg, wg->d1, wg_irq_d1, "data1");
	if (ret)
		return ret;

	wg->id = ida_alloc(&wg_ida, GFP_KERNEL);
	if (wg->id < 0)
		return wg->id;
	ret = devm_add_action_or_reset(dev, wg_release_id, wg);
	if (ret)
		return ret;

	snprintf(wg->name, sizeof(wg->name), "wiegand%d", wg->id);
	wg->misc.minor = MISC_DYNAMIC_MINOR;
	wg->misc.name = wg->name;
	wg->misc.fops = &wg_fops;
	wg->misc.parent = dev;
	wg->misc.groups = wg_groups;
	ret = misc_register(&wg->misc);
	if (ret)
		return dev_err_probe(dev, ret, "misc device\n");
	ret = devm_add_action_or_reset(dev, wg_unregister, wg);
	if (ret)
		return ret;

	platform_set_drvdata(pdev, wg);
	dev_info(dev, "/dev/%s ready, %u ms frame timeout\n", wg->name, wg->frame_timeout_ms);
	return 0;
}

static const struct of_device_id wg_of_match[] = {
	{ .compatible = "gatekeeper,wiegand-reader" },
	{ }
};
MODULE_DEVICE_TABLE(of, wg_of_match);

static struct platform_driver wg_driver = {
	.probe = wg_probe,
	.driver = {
		.name = "wiegand-rx",
		.of_match_table = wg_of_match,
	},
};
module_platform_driver(wg_driver);

MODULE_AUTHOR("Adewale Babalola");
MODULE_DESCRIPTION("GPIO Wiegand card reader receiver");
MODULE_LICENSE("GPL");
