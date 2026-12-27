// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *  Acer Predator/Nitro vendor-specific sysfs frontend.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/bitops.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/kstrtox.h>
#include <linux/mutex.h>
#include <linux/sysfs.h>
#include <linux/types.h>
#include <linux/wmi.h>

#include "linuwu_sense.h"
#include "linuwu_sense_battery.h"
#include "linuwu_sense_fan.h"
#include "linuwu_sense_gaming.h"
#include "linuwu_sense_sysfs.h"

/*
 * USB Charging
 */
static ssize_t predator_usb_charging_show(struct device *dev,
					  struct device_attribute *attr,
					  char *buf)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	int percent;
	int err;

	mutex_lock(&acer->lock);
	err = linuwu_sense_battery_get_usb_charging(
		linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_APGE),
		&percent);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return sysfs_emit(buf, "%d\n", percent);
}

static ssize_t predator_usb_charging_store(struct device *dev,
					   struct device_attribute *attr,
					   const char *buf, size_t count)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	u8 val;
	int err;

	if (kstrtou8(buf, 10, &val))
		return -EINVAL;
	if (val != 0 && val != 10 && val != 20 && val != 30)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_battery_set_usb_charging(
		linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_APGE), val);
	if (!err)
		linuwu_sense_note_write_locked(acer, LS_FEAT_USB_CHARGING);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return count;
}

/*
 * Battery Calibration
 */
static ssize_t predator_battery_calibration_show(struct device *dev,
						 struct device_attribute *attr,
						 char *buf)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	int enabled;
	int err;

	mutex_lock(&acer->lock);
	err = linuwu_sense_battery_get_mode(
		linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_BATTERY),
		LINUWU_SENSE_BATTERY_MODE_CALIBRATION, &enabled);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return sysfs_emit(buf, "%d\n", enabled);
}

static ssize_t predator_battery_calibration_store(struct device *dev,
						  struct device_attribute *attr,
						  const char *buf, size_t count)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	u8 val;
	int err;

	if (kstrtou8(buf, 10, &val))
		return -EINVAL;

	if (val != 0 && val != 1)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_battery_set_mode(
		linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_BATTERY),
		LINUWU_SENSE_BATTERY_MODE_CALIBRATION, val);
	if (!err)
		linuwu_sense_note_write_locked(acer,
					       LS_FEAT_BATTERY_CALIBRATION);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return count;
}

static ssize_t predator_turbo_mode_show(struct device *dev,
					struct device_attribute *attr,
					char *buf)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	struct wmi_device *wdev;
	enum linuwu_sense_fan_mode mode;
	bool enabled = true;
	bool have_fan = false;
	int err;

	if (!linuwu_sense_fan_control_supported(acer))
		return -EOPNOTSUPP;

	mutex_lock(&acer->lock);
	wdev = linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_GAMING);
	if (!wdev) {
		if (acer->fan.cpu_control)
			acer->fan.mode_uncertain |= BIT(LINUWU_SENSE_FAN_CPU);
		if (acer->fan.gpu_control)
			acer->fan.mode_uncertain |= BIT(LINUWU_SENSE_FAN_GPU);
		err = -ENODEV;
		goto out;
	}

	if (acer->fan.cpu_control) {
		err = linuwu_sense_fan_get_mode(wdev, LINUWU_SENSE_FAN_CPU,
						&mode);
		if (err) {
			acer->fan.mode_uncertain |= BIT(LINUWU_SENSE_FAN_CPU);
			goto out;
		}
		acer->fan.mode_uncertain &= ~BIT(LINUWU_SENSE_FAN_CPU);
		have_fan = true;
		if (mode != LINUWU_SENSE_FAN_MODE_TURBO)
			enabled = false;
	}

	if (acer->fan.gpu_control) {
		err = linuwu_sense_fan_get_mode(wdev, LINUWU_SENSE_FAN_GPU,
						&mode);
		if (err) {
			acer->fan.mode_uncertain |= BIT(LINUWU_SENSE_FAN_GPU);
			goto out;
		}
		acer->fan.mode_uncertain &= ~BIT(LINUWU_SENSE_FAN_GPU);
		have_fan = true;
		if (mode != LINUWU_SENSE_FAN_MODE_TURBO)
			enabled = false;
	}

	err = have_fan ? 0 : -EIO;
out:
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return sysfs_emit(buf, "%d\n", enabled ? 1 : 0);
}

static ssize_t predator_turbo_mode_store(struct device *dev,
					 struct device_attribute *attr,
					 const char *buf, size_t count)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	u8 written = 0;
	u8 val;
	int err;

	if (!linuwu_sense_fan_control_supported(acer))
		return -EOPNOTSUPP;

	if (kstrtou8(buf, 10, &val))
		return -EINVAL;
	if (val > 1)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_fan_set_turbo_mode_locked(acer, val, &written);
	if (!err && written) {
		linuwu_sense_note_write_locked(acer, LS_FEAT_FAN_CONTROL);
		acer->caps.evidence.fan_write |= written;
	}
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return count;
}
/*
 * LCD OVERRIDE CONTROLS
 */
static ssize_t predator_lcd_override_show(struct device *dev,
					  struct device_attribute *attr,
					  char *buf)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	int state;
	int err;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_lcd_override(acer, &state);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return sysfs_emit(buf, "%d\n", state);
}

static ssize_t predator_lcd_override_store(struct device *dev,
					   struct device_attribute *attr,
					   const char *buf, size_t count)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	u8 val;
	int err;

	if (kstrtou8(buf, 10, &val))
		return -EINVAL;
	if (val != 0 && val != 1)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_set_lcd_override(acer, val == 1);
	if (!err)
		linuwu_sense_note_write_locked(acer, LS_FEAT_LCD_OVERRIDE);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return count;
}

/*
 * BACKLIGHT 30 SEC TIMEOUT
 */

static ssize_t predator_backlight_timeout_show(struct device *dev,
					       struct device_attribute *attr,
					       char *buf)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	int state;
	int err;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_backlight_timeout(acer, &state);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return sysfs_emit(buf, "%d\n", state);
}

static ssize_t predator_backlight_timeout_store(struct device *dev,
						struct device_attribute *attr,
						const char *buf, size_t count)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	u8 val;
	int err;

	if (kstrtou8(buf, 10, &val))
		return -EINVAL;
	if (val != 0 && val != 1)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_set_backlight_timeout(acer, val == 1);
	if (!err)
		linuwu_sense_note_write_locked(acer, LS_FEAT_BACKLIGHT_TIMEOUT);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return count;
}

/*
 * System Boot Animation & Sound
 */
static ssize_t predator_boot_animation_sound_show(struct device *dev,
						  struct device_attribute *attr,
						  char *buf)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	int state;
	int err;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_boot_animation_sound(acer, &state);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return sysfs_emit(buf, "%d\n", state);
}

static ssize_t
predator_boot_animation_sound_store(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct acer_wmi *acer = dev_get_drvdata(dev);
	u8 val;
	int err;

	if (kstrtou8(buf, 10, &val))
		return -EINVAL;
	if (val != 0 && val != 1)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_set_boot_animation_sound(acer, val == 1);
	if (!err)
		linuwu_sense_note_write_locked(acer, LS_FEAT_BOOT_ANIMATION);
	mutex_unlock(&acer->lock);
	if (err)
		return err;

	return count;
}

/*
 * predator sense attributes
 */
static struct device_attribute boot_animation_sound =
	__ATTR(boot_animation_sound, 0644, predator_boot_animation_sound_show,
	       predator_boot_animation_sound_store);
static struct device_attribute backlight_timeout =
	__ATTR(backlight_timeout, 0644, predator_backlight_timeout_show,
	       predator_backlight_timeout_store);
static struct device_attribute usb_charging =
	__ATTR(usb_charging, 0644, predator_usb_charging_show,
	       predator_usb_charging_store);
static struct device_attribute battery_calibration =
	__ATTR(battery_calibration, 0644, predator_battery_calibration_show,
	       predator_battery_calibration_store);
static struct device_attribute turbo_mode = __ATTR(
	turbo_mode, 0644, predator_turbo_mode_show, predator_turbo_mode_store);
static struct device_attribute lcd_override =
	__ATTR(lcd_override, 0644, predator_lcd_override_show,
	       predator_lcd_override_store);
static struct attribute *predator_sense_attrs[] = { &lcd_override.attr,
						    &turbo_mode.attr,
						    &battery_calibration.attr,
						    &usb_charging.attr,
						    &backlight_timeout.attr,
						    &boot_animation_sound.attr,
						    NULL };

static umode_t ls_sense_attr_is_visible(struct acer_wmi *acer,
					struct attribute *attr)
{
	if (!acer)
		return 0;

	if (attr == &turbo_mode.attr)
		return linuwu_sense_fan_control_supported(acer) ? attr->mode : 0;
	if (attr == &lcd_override.attr)
		return (acer->caps.effective & LS_FEAT_LCD_OVERRIDE) ? attr->mode : 0;
	if (attr == &battery_calibration.attr)
		return (acer->caps.effective & LS_FEAT_BATTERY_CALIBRATION) ?
			       attr->mode :
			       0;
	if (attr == &usb_charging.attr)
		return (acer->caps.effective & LS_FEAT_USB_CHARGING) ? attr->mode : 0;
	if (attr == &backlight_timeout.attr)
		return (acer->caps.effective & LS_FEAT_BACKLIGHT_TIMEOUT) ?
			       attr->mode :
			       0;
	if (attr == &boot_animation_sound.attr)
		return (acer->caps.effective & LS_FEAT_BOOT_ANIMATION) ? attr->mode :
								   0;

	return attr->mode;
}

static umode_t predator_sense_attr_is_visible(struct kobject *kobj,
					      struct attribute *attr, int n)
{
	struct device *dev = kobj_to_dev(kobj);

	return ls_sense_attr_is_visible(dev_get_drvdata(dev), attr);
}

static umode_t nitro_sense_attr_is_visible(struct kobject *kobj,
					   struct attribute *attr, int n)
{
	struct device *dev = kobj_to_dev(kobj);

	return ls_sense_attr_is_visible(dev_get_drvdata(dev), attr);
}

static struct attribute_group predator_sense_attr_group = {
	.name = "predator_sense",
	.attrs = predator_sense_attrs,
	.is_visible = predator_sense_attr_is_visible,
};

static struct attribute *nitro_sense_v4_attrs[] = {
	&lcd_override.attr,	 &battery_calibration.attr,  &usb_charging.attr,
	&backlight_timeout.attr, &boot_animation_sound.attr, NULL
};

static struct attribute_group nitro_sense_v4_attr_group = {
	.name = "nitro_sense",
	.attrs = nitro_sense_v4_attrs,
	.is_visible = nitro_sense_attr_is_visible,
};

/* nitro sense attributes */
static struct attribute *nitro_sense_attrs[] = { &battery_calibration.attr,
						 &usb_charging.attr,
						 &backlight_timeout.attr,
						 NULL };
static struct attribute_group nitro_sense_attr_group = {
	.name = "nitro_sense",
	.attrs = nitro_sense_attrs,
	.is_visible = nitro_sense_attr_is_visible,
};

void linuwu_sense_sysfs_init(struct acer_wmi *acer)
{
	int err;

	if (acer->capability & ACER_CAP_PREDATOR_SENSE) {
		err = devm_device_add_group(acer->dev, &predator_sense_attr_group);
		if (err)
			dev_warn(acer->dev,
				 "predator_sense attributes disabled: %d\n", err);
	}

	if (acer->capability & ACER_CAP_NITRO_SENSE_V4) {
		err = devm_device_add_group(acer->dev, &nitro_sense_v4_attr_group);
		if (err)
			dev_warn(acer->dev,
				 "nitro_sense attributes disabled: %d\n", err);
	}

	if (acer->capability & ACER_CAP_NITRO_SENSE) {
		err = devm_device_add_group(acer->dev, &nitro_sense_attr_group);
		if (err)
			dev_warn(acer->dev,
				 "nitro_sense attributes disabled: %d\n", err);
	}
}
