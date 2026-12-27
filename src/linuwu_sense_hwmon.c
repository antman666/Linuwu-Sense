// SPDX-License-Identifier: GPL-2.0
/*
 * hwmon frontend for the Acer Predator/Nitro WMI driver.
 *
 * Sensor channels are adapted from the Gaming WMI backend. Fan control is
 * delegated entirely to the fan manager, which owns firmware access, channel
 * state, locking, verification and rollback.
 */

#include <linux/device.h>
#include <linux/hwmon.h>
#include <linux/kernel.h>
#include <linux/math.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/units.h>

#include "linuwu_sense.h"
#include "linuwu_sense_fan.h"
#include "linuwu_sense_feature.h"
#include "linuwu_sense_gaming.h"
#include "linuwu_sense_hwmon.h"

struct acer_wmi_hwmon_data {
	struct acer_wmi *acer;
	u64 supported_sensors;
};

static const enum linuwu_sense_gaming_sensor acer_wmi_temp_channel_to_sensor[] = {
	[0] = LINUWU_SENSE_GAMING_SENSOR_CPU_TEMPERATURE,
	[1] = LINUWU_SENSE_GAMING_SENSOR_GPU_TEMPERATURE,
	[2] = LINUWU_SENSE_GAMING_SENSOR_EXTERNAL_TEMPERATURE_2,
};

static enum linuwu_sense_fan acer_wmi_hwmon_channel_to_fan(int channel)
{
	return channel == 0 ? LINUWU_SENSE_FAN_CPU : LINUWU_SENSE_FAN_GPU;
}

static umode_t acer_wmi_hwmon_is_visible(const void *data,
					 enum hwmon_sensor_types type, u32 attr,
					 int channel)
{
	const struct acer_wmi_hwmon_data *hwmon = data;
	enum linuwu_sense_gaming_sensor sensor;

	switch (type) {
	case hwmon_temp:
		sensor = acer_wmi_temp_channel_to_sensor[channel];
		break;
	case hwmon_fan:
		return linuwu_sense_fan_rpm_supported(
			       hwmon->acer,
			       acer_wmi_hwmon_channel_to_fan(channel)) ?
			       0444 :
			       0;
	case hwmon_pwm:
		return linuwu_sense_fan_channel_supported(
			       hwmon->acer,
			       acer_wmi_hwmon_channel_to_fan(channel)) ?
			       0644 :
			       0;
	default:
		return 0;
	}

	if (linuwu_sense_gaming_sensor_is_supported(hwmon->supported_sensors,
						    sensor))
		return 0444;

	return 0;
}

static int acer_wmi_hwmon_pwm_read(struct acer_wmi *acer, int channel,
				   u32 attr, long *val)
{
	enum linuwu_sense_fan_mode mode;
	enum linuwu_sense_fan fan = acer_wmi_hwmon_channel_to_fan(channel);
	u8 percentage;
	int err;

	if (attr == hwmon_pwm_input) {
		err = linuwu_sense_fan_get_pwm(acer, fan, &percentage);
		if (err)
			return err;

		*val = DIV_ROUND_CLOSEST(percentage * 255, 100);
		return 0;
	}

	err = linuwu_sense_fan_get_mode(acer, fan, &mode);
	if (err)
		return err;

	switch (mode) {
	case LINUWU_SENSE_FAN_MODE_TURBO:
		*val = 0;
		break;
	case LINUWU_SENSE_FAN_MODE_CUSTOM:
		*val = 1;
		break;
	case LINUWU_SENSE_FAN_MODE_AUTO:
		*val = 2;
		break;
	default:
		return -EIO;
	}

	return 0;
}

static int acer_wmi_hwmon_read(struct device *dev,
			       enum hwmon_sensor_types type, u32 attr,
			       int channel, long *val)
{
	struct acer_wmi_hwmon_data *hwmon = dev_get_drvdata(dev);
	enum linuwu_sense_gaming_sensor sensor;
	struct acer_wmi *acer;
	long value;
	int err;

	if (!hwmon || !hwmon->acer)
		return -ENODEV;

	acer = hwmon->acer;
	if (type == hwmon_pwm)
		return acer_wmi_hwmon_pwm_read(acer, channel, attr, val);
	if (type == hwmon_fan)
		return linuwu_sense_fan_get_rpm(
			acer, acer_wmi_hwmon_channel_to_fan(channel), val);

	switch (type) {
	case hwmon_temp:
		sensor = acer_wmi_temp_channel_to_sensor[channel];
		break;
	default:
		return -EOPNOTSUPP;
	}

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_read_sensor(acer, sensor, &value);
	mutex_unlock(&acer->lock);
	if (err < 0)
		return err;

	*val = value * MILLIDEGREE_PER_DEGREE;

	return 0;
}

static int acer_wmi_hwmon_pwm_write(struct acer_wmi *acer, int channel,
				    u32 attr, long val)
{
	enum linuwu_sense_fan_mode mode;
	enum linuwu_sense_fan fan = acer_wmi_hwmon_channel_to_fan(channel);
	int percentage;

	if (attr == hwmon_pwm_input) {
		if (val < 0 || val > 255)
			return -EINVAL;

		percentage = DIV_ROUND_CLOSEST(val * 100, 255);
		return linuwu_sense_fan_set_pwm(acer, fan, percentage);
	}

	switch (val) {
	case 0:
		mode = LINUWU_SENSE_FAN_MODE_TURBO;
		break;
	case 1:
		mode = LINUWU_SENSE_FAN_MODE_CUSTOM;
		break;
	case 2:
		mode = LINUWU_SENSE_FAN_MODE_AUTO;
		break;
	default:
		return -EINVAL;
	}

	return linuwu_sense_fan_set_mode(acer, fan, mode);
}

static int acer_wmi_hwmon_write(struct device *dev,
				enum hwmon_sensor_types type, u32 attr,
				int channel, long val)
{
	struct acer_wmi_hwmon_data *hwmon = dev_get_drvdata(dev);

	if (!hwmon || !hwmon->acer)
		return -ENODEV;
	if (type != hwmon_pwm)
		return -EOPNOTSUPP;

	if (attr != hwmon_pwm_input && attr != hwmon_pwm_enable)
		return -EOPNOTSUPP;

	return acer_wmi_hwmon_pwm_write(hwmon->acer, channel, attr, val);
}

static const struct hwmon_channel_info *const acer_wmi_hwmon_info[] = {
	HWMON_CHANNEL_INFO(temp, HWMON_T_INPUT, HWMON_T_INPUT, HWMON_T_INPUT),
	HWMON_CHANNEL_INFO(fan, HWMON_F_INPUT, HWMON_F_INPUT),
	HWMON_CHANNEL_INFO(pwm, HWMON_PWM_INPUT | HWMON_PWM_ENABLE,
			   HWMON_PWM_INPUT | HWMON_PWM_ENABLE),
	NULL
};

static const struct hwmon_ops acer_wmi_hwmon_ops = {
	.read = acer_wmi_hwmon_read,
	.write = acer_wmi_hwmon_write,
	.is_visible = acer_wmi_hwmon_is_visible,
};

static const struct hwmon_chip_info acer_wmi_hwmon_chip_info = {
	.ops = &acer_wmi_hwmon_ops,
	.info = acer_wmi_hwmon_info,
};

int acer_wmi_hwmon_init(struct acer_wmi *acer, struct device *dev)
{
	struct acer_wmi_hwmon_data *hwmon_data;
	struct device *hwmon;

	hwmon_data = devm_kzalloc(dev, sizeof(*hwmon_data), GFP_KERNEL);
	if (!hwmon_data)
		return -ENOMEM;

	hwmon_data->acer = acer;
	hwmon_data->supported_sensors =
		linuwu_sense_feature_sensor_mask(acer);

	/* Nothing to expose when neither sensors nor fan control exist. */
	if (!hwmon_data->supported_sensors &&
	    !linuwu_sense_fan_control_supported(acer))
		return 0;

	hwmon = devm_hwmon_device_register_with_info(
		dev, "acer", hwmon_data, &acer_wmi_hwmon_chip_info, NULL);
	if (IS_ERR(hwmon)) {
		dev_err(dev, "Could not register acer hwmon device\n");
		return PTR_ERR(hwmon);
	}

	return 0;
}
