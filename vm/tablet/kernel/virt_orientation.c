// SPDX-License-Identifier: GPL-2.0
/*
 * VM stand-in for the reMarkable orientation sensor.
 *
 * Presents an IIO device named "lis2dw12_orientation" with the same single
 * event channel the ST LIS2DW12 driver registers (IIO_ROT, change/either,
 * enable attribute), so user space that looks the device up through libiio
 * finds it. No hardware behind it. Writing 0..3 to the "inject" attribute
 * pushes an orientation event using the reMarkable direction encoding:
 *   0 = normal (EITHER), 1 = bottom up (RISING),
 *   2 = right up (FALLING), 3 = left up (NONE).
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/iio/iio.h>
#include <linux/iio/events.h>
#include <linux/iio/sysfs.h>

struct virt_orient {
	bool enabled;
};

static const struct iio_event_spec virt_orient_event = {
	.type = IIO_EV_TYPE_CHANGE,
	.dir = IIO_EV_DIR_EITHER,
	.mask_separate = BIT(IIO_EV_INFO_ENABLE),
};

static const struct iio_chan_spec virt_orient_channels[] = {
	{
		.type = IIO_ROT,
		.modified = 0,
		.scan_index = -1,
		.indexed = -1,
		.event_spec = &virt_orient_event,
		.num_event_specs = 1,
	},
};

static int virt_orient_read_event_config(struct iio_dev *indio_dev,
					 const struct iio_chan_spec *chan,
					 enum iio_event_type type,
					 enum iio_event_direction dir)
{
	struct virt_orient *vo = iio_priv(indio_dev);

	return vo->enabled;
}

static int virt_orient_write_event_config(struct iio_dev *indio_dev,
					  const struct iio_chan_spec *chan,
					  enum iio_event_type type,
					  enum iio_event_direction dir,
					  int state)
{
	struct virt_orient *vo = iio_priv(indio_dev);

	vo->enabled = !!state;
	return 0;
}

static ssize_t inject_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t len)
{
	static const enum iio_event_direction dirs[] = {
		IIO_EV_DIR_EITHER, IIO_EV_DIR_RISING,
		IIO_EV_DIR_FALLING, IIO_EV_DIR_NONE,
	};
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	unsigned int v;

	if (kstrtouint(buf, 0, &v) || v >= ARRAY_SIZE(dirs))
		return -EINVAL;
	iio_push_event(indio_dev,
		       IIO_UNMOD_EVENT_CODE(IIO_ROT, -1, IIO_EV_TYPE_CHANGE, dirs[v]),
		       iio_get_time_ns(indio_dev));
	return len;
}
static IIO_DEVICE_ATTR_WO(inject, 0);

static struct attribute *virt_orient_attrs[] = {
	&iio_dev_attr_inject.dev_attr.attr,
	NULL,
};

static const struct attribute_group virt_orient_attr_group = {
	.attrs = virt_orient_attrs,
};

static const struct iio_info virt_orient_info = {
	.attrs = &virt_orient_attr_group,
	.read_event_config = virt_orient_read_event_config,
	.write_event_config = virt_orient_write_event_config,
};

static int virt_orient_probe(struct platform_device *pdev)
{
	struct iio_dev *indio_dev;

	indio_dev = devm_iio_device_alloc(&pdev->dev, sizeof(struct virt_orient));
	if (!indio_dev)
		return -ENOMEM;
	indio_dev->name = "lis2dw12_orientation";
	indio_dev->info = &virt_orient_info;
	indio_dev->modes = INDIO_DIRECT_MODE;
	indio_dev->channels = virt_orient_channels;
	indio_dev->num_channels = ARRAY_SIZE(virt_orient_channels);
	return devm_iio_device_register(&pdev->dev, indio_dev);
}

static struct platform_driver virt_orient_driver = {
	.driver = { .name = "rm-virt-orientation" },
	.probe = virt_orient_probe,
};

static struct platform_device *virt_orient_pdev;

static int __init virt_orient_init(void)
{
	int ret = platform_driver_register(&virt_orient_driver);

	if (ret)
		return ret;
	virt_orient_pdev = platform_device_register_simple("rm-virt-orientation", -1, NULL, 0);
	if (IS_ERR(virt_orient_pdev)) {
		platform_driver_unregister(&virt_orient_driver);
		return PTR_ERR(virt_orient_pdev);
	}
	return 0;
}
device_initcall(virt_orient_init);

MODULE_DESCRIPTION("VM stand-in for the reMarkable orientation sensor");
MODULE_LICENSE("GPL");
