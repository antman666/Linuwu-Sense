// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *  Predator Gaming WMI protocol access for the Acer WMI Laptop Extras driver.
 *
 *  This module implements the hardware commands of the Predator Gaming WMI
 *  interface and the Predator/Nitro sensor readings of its "get system info"
 *  command. APGE system functions are implemented by linuwu_sense_apge.c.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/bitfield.h>
#include <linux/bitops.h>
#include <linux/kernel.h>
#include <linux/lockdep.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/unaligned.h>
#include <linux/wmi.h>

#include "linuwu_sense.h"
#include "linuwu_sense_gaming.h"

/*
 * Method IDs of the Predator Gaming WMI device
 */
#define ACER_WMID_GET_GAMING_PROFILE_METHODID 3
#define ACER_WMID_SET_GAMING_PROFILE_METHODID 1
#define ACER_WMID_GET_GAMING_SYS_INFO_METHODID 5
#define ACER_WMID_SET_GAMING_MISC_SETTING_METHODID 22
#define ACER_WMID_GET_GAMING_MISC_SETTING_METHODID 23

/*
 * Command values of the "get system info" method
 */
#define ACER_WMID_CMD_GET_PREDATOR_V4_BAT_STATUS 0x02
#define ACER_WMID_CMD_GET_PREDATOR_V4_SUPPORTED_SENSORS 0x0000
#define ACER_WMID_CMD_GET_PREDATOR_V4_SENSOR_READING 0x0001

/*
 * The return status must be zero for a command to have succeeded
 */
#define ACER_PREDATOR_V4_RETURN_STATUS_BIT_MASK GENMASK_ULL(7, 0)

#define ACER_GAMING_MISC_SETTING_STATUS_MASK GENMASK_ULL(7, 0)
#define ACER_GAMING_MISC_SETTING_INDEX_MASK GENMASK_ULL(7, 0)
#define ACER_GAMING_MISC_SETTING_VALUE_MASK GENMASK_ULL(15, 8)

/*
 * Bit fields of the "get system info" sensor commands
 */
#define ACER_PREDATOR_V4_SENSOR_INDEX_BIT_MASK GENMASK_ULL(15, 8)
#define ACER_PREDATOR_V4_SENSOR_READING_BIT_MASK GENMASK_ULL(23, 8)
#define ACER_PREDATOR_V4_SUPPORTED_SENSORS_BIT_MASK GENMASK_ULL(39, 24)

/*
 * Misc setting indices of the Predator Gaming WMI interface
 */
#define ACER_WMID_MISC_SETTING_BOOT_ANIMATION_SOUND 0x0006
#define ACER_WMID_MISC_SETTING_SUPPORTED_PROFILES 0x000A
#define ACER_WMID_MISC_SETTING_PLATFORM_PROFILE 0x000B

/*
 * Decode the result of a Predator Gaming WMI method. Some of the commands are
 * only answered with a u32 value while others return a full u64 value.
 */
static int linuwu_sense_gaming_decode_result(const struct wmi_buffer *output,
					     u64 *result)
{
	if (!output->data)
		return -EIO;

	if (output->length >= sizeof(*result))
		*result = get_unaligned_le64(output->data);
	else if (output->length >= sizeof(u32))
		*result = get_unaligned_le32(output->data);
	else
		return -EIO;

	return 0;
}

static int linuwu_sense_gaming_get_sys_info_locked(
	struct acer_wmi *acer, u32 command, u64 *out)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_GAMING);
	u64 input_value = command;
	struct wmi_buffer input = {
		.length = sizeof(input_value),
		.data = &input_value,
	};
	struct wmi_buffer output = {};
	u64 result;
	int err;

	lockdep_assert_held(&acer->lock);
	if (!wdev)
		return -ENODEV;

	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_GET_GAMING_SYS_INFO_METHODID,
				   &input, &output, sizeof(u32));
	if (err)
		goto out;

	err = linuwu_sense_gaming_decode_result(&output, &result);
	if (err)
		goto out;

	/* The return status must be zero for the operation to have succeeded */
	if (FIELD_GET(ACER_PREDATOR_V4_RETURN_STATUS_BIT_MASK, result)) {
		err = -EIO;
		goto out;
	}

	*out = result;
	err = 0;
out:
	kfree(output.data);
	return err;
}

int linuwu_sense_gaming_get_power_source_locked(struct acer_wmi *acer,
						 bool *on_ac)
{
	u64 status;
	int err;

	lockdep_assert_held(&acer->lock);

	err = linuwu_sense_gaming_get_sys_info_locked(
		acer, ACER_WMID_CMD_GET_PREDATOR_V4_BAT_STATUS, &status);
	if (err)
		return err;

	*on_ac = !!status;

	return 0;
}

static int linuwu_sense_gaming_get_supported_sensors_locked(
	struct acer_wmi *acer, u64 *sensors)
{
	u64 result;
	int err;

	lockdep_assert_held(&acer->lock);

	err = linuwu_sense_gaming_get_sys_info_locked(
		acer, ACER_WMID_CMD_GET_PREDATOR_V4_SUPPORTED_SENSORS, &result);
	if (err)
		return err;

	*sensors =
		FIELD_GET(ACER_PREDATOR_V4_SUPPORTED_SENSORS_BIT_MASK, result);

	return 0;
}

bool linuwu_sense_gaming_sensor_is_supported(
	u64 sensors, enum linuwu_sense_gaming_sensor sensor)
{
	/* The firmware reports one bit per sensor ID, starting at bit 0 */
	return sensors & BIT(sensor - 1);
}

int linuwu_sense_gaming_read_sensor_locked(struct acer_wmi *acer,
				    enum linuwu_sense_gaming_sensor sensor,
				    long *value)
{
	u64 command = ACER_WMID_CMD_GET_PREDATOR_V4_SENSOR_READING;
	u64 result;
	int err;

	lockdep_assert_held(&acer->lock);

	command |= FIELD_PREP(ACER_PREDATOR_V4_SENSOR_INDEX_BIT_MASK, sensor);

	err = linuwu_sense_gaming_get_sys_info_locked(acer, command, &result);
	if (err)
		return err;

	*value = FIELD_GET(ACER_PREDATOR_V4_SENSOR_READING_BIT_MASK, result);

	return 0;
}

static int linuwu_sense_gaming_set_misc_setting(struct acer_wmi *acer,
						u8 setting, u8 value)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_GAMING);
	u64 input_value = 0;
	struct wmi_buffer input = {
		.length = sizeof(input_value),
		.data = &input_value,
	};
	struct wmi_buffer output = {};
	u64 result;
	int err;

	lockdep_assert_held(&acer->lock);
	if (!wdev)
		return -ENODEV;

	input_value |= FIELD_PREP(ACER_GAMING_MISC_SETTING_INDEX_MASK, setting);
	input_value |= FIELD_PREP(ACER_GAMING_MISC_SETTING_VALUE_MASK, value);

	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_SET_GAMING_MISC_SETTING_METHODID,
				   &input, &output, sizeof(u32));
	if (err)
		goto out;

	err = linuwu_sense_gaming_decode_result(&output, &result);
	if (err)
		goto out;

	/* The return status must be zero for the operation to have succeeded */
	if (FIELD_GET(ACER_GAMING_MISC_SETTING_STATUS_MASK, result))
		err = -EIO;

out:
	kfree(output.data);
	return err;
}

static int linuwu_sense_gaming_get_misc_setting(struct acer_wmi *acer,
						u8 setting, u8 *value)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_GAMING);
	u32 input_value = 0;
	struct wmi_buffer input = {
		.length = sizeof(input_value),
		.data = &input_value,
	};
	struct wmi_buffer output = {};
	u64 result;
	int err;

	lockdep_assert_held(&acer->lock);
	if (!wdev)
		return -ENODEV;

	input_value |= FIELD_PREP(ACER_GAMING_MISC_SETTING_INDEX_MASK, setting);

	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_GET_GAMING_MISC_SETTING_METHODID,
				   &input, &output, sizeof(u32));
	if (err)
		goto out;

	err = linuwu_sense_gaming_decode_result(&output, &result);
	if (err)
		goto out;

	/* The return status must be zero for the operation to have succeeded */
	if (FIELD_GET(ACER_GAMING_MISC_SETTING_STATUS_MASK, result)) {
		err = -EIO;
		goto out;
	}

	*value = FIELD_GET(ACER_GAMING_MISC_SETTING_VALUE_MASK, result);
	err = 0;
out:
	kfree(output.data);
	return err;
}

/*
 * Predator thermal profiles as understood by the Predator Gaming WMI
 * interface.
 */
enum acer_predator_v4_thermal_profile {
	ACER_PREDATOR_V4_THERMAL_PROFILE_QUIET = 0x00,
	ACER_PREDATOR_V4_THERMAL_PROFILE_BALANCED = 0x01,
	ACER_PREDATOR_V4_THERMAL_PROFILE_PERFORMANCE = 0x04,
	ACER_PREDATOR_V4_THERMAL_PROFILE_TURBO = 0x05,
	ACER_PREDATOR_V4_THERMAL_PROFILE_ECO = 0x06,
};

static int linuwu_sense_gaming_profile_to_acer(
	enum linuwu_sense_thermal_profile profile, u8 *acer_profile)
{
	switch (profile) {
	case LINUWU_SENSE_THERMAL_PROFILE_LOW_POWER:
		*acer_profile = ACER_PREDATOR_V4_THERMAL_PROFILE_ECO;
		break;
	case LINUWU_SENSE_THERMAL_PROFILE_QUIET:
		*acer_profile = ACER_PREDATOR_V4_THERMAL_PROFILE_QUIET;
		break;
	case LINUWU_SENSE_THERMAL_PROFILE_BALANCED:
		*acer_profile = ACER_PREDATOR_V4_THERMAL_PROFILE_BALANCED;
		break;
	case LINUWU_SENSE_THERMAL_PROFILE_BALANCED_PERFORMANCE:
		*acer_profile = ACER_PREDATOR_V4_THERMAL_PROFILE_PERFORMANCE;
		break;
	case LINUWU_SENSE_THERMAL_PROFILE_PERFORMANCE:
		*acer_profile = ACER_PREDATOR_V4_THERMAL_PROFILE_TURBO;
		break;
	default:
		return -EOPNOTSUPP;
	}

	return 0;
}

static int linuwu_sense_gaming_profile_from_acer(
	u8 acer_profile, enum linuwu_sense_thermal_profile *profile)
{
	switch (acer_profile) {
	case ACER_PREDATOR_V4_THERMAL_PROFILE_TURBO:
		*profile = LINUWU_SENSE_THERMAL_PROFILE_PERFORMANCE;
		break;
	case ACER_PREDATOR_V4_THERMAL_PROFILE_PERFORMANCE:
		*profile = LINUWU_SENSE_THERMAL_PROFILE_BALANCED_PERFORMANCE;
		break;
	case ACER_PREDATOR_V4_THERMAL_PROFILE_BALANCED:
		*profile = LINUWU_SENSE_THERMAL_PROFILE_BALANCED;
		break;
	case ACER_PREDATOR_V4_THERMAL_PROFILE_QUIET:
		*profile = LINUWU_SENSE_THERMAL_PROFILE_QUIET;
		break;
	case ACER_PREDATOR_V4_THERMAL_PROFILE_ECO:
		*profile = LINUWU_SENSE_THERMAL_PROFILE_LOW_POWER;
		break;
	default:
		return -EOPNOTSUPP;
	}

	return 0;
}

int linuwu_sense_gaming_get_thermal_profile_locked(
	struct acer_wmi *acer, enum linuwu_sense_thermal_profile *profile)
{
	u8 acer_profile;
	int err;

	lockdep_assert_held(&acer->lock);

	err = linuwu_sense_gaming_get_misc_setting(
		acer, ACER_WMID_MISC_SETTING_PLATFORM_PROFILE, &acer_profile);
	if (err)
		return err;

	return linuwu_sense_gaming_profile_from_acer(acer_profile, profile);
}

int linuwu_sense_gaming_set_thermal_profile_locked(
	struct acer_wmi *acer, enum linuwu_sense_thermal_profile profile)
{
	u8 acer_profile;
	int err;

	lockdep_assert_held(&acer->lock);

	err = linuwu_sense_gaming_profile_to_acer(profile, &acer_profile);
	if (err)
		return err;

	return linuwu_sense_gaming_set_misc_setting(
		acer, ACER_WMID_MISC_SETTING_PLATFORM_PROFILE, acer_profile);
}

int linuwu_sense_gaming_get_supported_thermal_profiles_locked(
	struct acer_wmi *acer, unsigned long *choices)
{
	u8 supported = 0;
	int err;

	lockdep_assert_held(&acer->lock);

	/* The firmware bitmap is returned as a single byte */
	err = linuwu_sense_gaming_get_misc_setting(
		acer, ACER_WMID_MISC_SETTING_SUPPORTED_PROFILES, &supported);
	if (err)
		return err;

	if (supported & BIT(ACER_PREDATOR_V4_THERMAL_PROFILE_ECO))
		set_bit(LINUWU_SENSE_THERMAL_PROFILE_LOW_POWER, choices);
	if (supported & BIT(ACER_PREDATOR_V4_THERMAL_PROFILE_QUIET))
		set_bit(LINUWU_SENSE_THERMAL_PROFILE_QUIET, choices);
	if (supported & BIT(ACER_PREDATOR_V4_THERMAL_PROFILE_BALANCED))
		set_bit(LINUWU_SENSE_THERMAL_PROFILE_BALANCED, choices);
	if (supported & BIT(ACER_PREDATOR_V4_THERMAL_PROFILE_PERFORMANCE))
		set_bit(LINUWU_SENSE_THERMAL_PROFILE_BALANCED_PERFORMANCE,
			choices);
	if (supported & BIT(ACER_PREDATOR_V4_THERMAL_PROFILE_TURBO))
		set_bit(LINUWU_SENSE_THERMAL_PROFILE_PERFORMANCE, choices);

	return 0;
}

static int linuwu_sense_gaming_get_lcd_override_locked(struct acer_wmi *acer,
						 int *state)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_GAMING);
	u64 input_value = 0x00;
	struct wmi_buffer input = {
		.length = sizeof(input_value),
		.data = &input_value,
	};
	struct wmi_buffer output = {};
	u64 result;
	int err;

	lockdep_assert_held(&acer->lock);

	if (!wdev)
		return -ENODEV;

	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_GET_GAMING_PROFILE_METHODID,
				   &input, &output, sizeof(u32));
	if (err) {
		linuwu_sense_pr_dbg("Error getting lcd override status: %d\n", err);
		goto out;
	}

	err = linuwu_sense_gaming_decode_result(&output, &result);
	if (err) {
		linuwu_sense_pr_dbg("Error getting lcd override status: %d\n", err);
		goto out;
	}

	linuwu_sense_pr_dbg("lcd override get status: %llu\n", result);
	*state = result == 0x1000001000000 ? 1 : result == 0x1000000 ? 0 : -1;
	err = 0;
out:
	kfree(output.data);
	return err;
}

static int linuwu_sense_gaming_set_lcd_override_locked(struct acer_wmi *acer,
						 bool enable)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_GAMING);
	u64 input_value = enable ? 0x1000000000010 : 0x10;
	struct wmi_buffer input = {
		.length = sizeof(input_value),
		.data = &input_value,
	};
	struct wmi_buffer output = {};
	u64 result;
	int err;

	lockdep_assert_held(&acer->lock);

	if (!wdev)
		return -ENODEV;

	linuwu_sense_pr_dbg("lcd_override set value: %d\n", enable);
	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_SET_GAMING_PROFILE_METHODID,
				   &input, &output, sizeof(u32));
	if (err) {
		pr_err("Error setting lcd override status: %d\n", err);
		goto out;
	}

	err = linuwu_sense_gaming_decode_result(&output, &result);
	if (err) {
		pr_err("Error setting lcd override status: %d\n", err);
		goto out;
	}

	linuwu_sense_pr_dbg("lcd override set status: %llu\n", result);
	err = 0;
out:
	kfree(output.data);
	return err;
}

static int linuwu_sense_gaming_get_boot_animation_sound_locked(
	struct acer_wmi *acer, int *state)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_GAMING);
	u64 input_value = 0;
	struct wmi_buffer input = {
		.length = sizeof(input_value),
		.data = &input_value,
	};
	struct wmi_buffer output = {};
	u64 result;
	int err;

	lockdep_assert_held(&acer->lock);

	if (!wdev)
		return -ENODEV;

	input_value |= FIELD_PREP(ACER_GAMING_MISC_SETTING_INDEX_MASK,
				  ACER_WMID_MISC_SETTING_BOOT_ANIMATION_SOUND);
	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_GET_GAMING_MISC_SETTING_METHODID,
				   &input, &output, sizeof(u32));
	if (err) {
		linuwu_sense_pr_dbg("Error getting boot_animation_sound status: %d\n", err);
		goto out;
	}

	err = linuwu_sense_gaming_decode_result(&output, &result);
	if (err) {
		linuwu_sense_pr_dbg("Error getting boot_animation_sound status: %d\n", err);
		goto out;
	}

	linuwu_sense_pr_dbg("boot_animation_sound get status: %llu\n", result);
	*state = result == 0x100 ? 1 : result == 0 ? 0 : -1;
	err = 0;
out:
	kfree(output.data);
	return err;
}

static int linuwu_sense_gaming_set_boot_animation_sound_locked(
	struct acer_wmi *acer, bool enable)
{
	lockdep_assert_held(&acer->lock);
	linuwu_sense_pr_dbg("boot_animation_sound set value: %d\n", enable);
	return linuwu_sense_gaming_set_misc_setting(
		acer, ACER_WMID_MISC_SETTING_BOOT_ANIMATION_SOUND, enable);
}

int linuwu_sense_gaming_get_power_source(struct acer_wmi *acer, bool *on_ac)
{
	int err;

	if (!acer || !on_ac)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_power_source_locked(acer, on_ac);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_get_supported_sensors(struct acer_wmi *acer,
					      u64 *sensors)
{
	int err;

	if (!acer || !sensors)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_supported_sensors_locked(acer, sensors);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_read_sensor(struct acer_wmi *acer,
				    enum linuwu_sense_gaming_sensor sensor,
				    long *value)
{
	int err;

	if (!acer || !value)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_read_sensor_locked(acer, sensor, value);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_get_thermal_profile(
	struct acer_wmi *acer, enum linuwu_sense_thermal_profile *profile)
{
	int err;

	if (!acer || !profile)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_thermal_profile_locked(acer, profile);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_set_thermal_profile(
	struct acer_wmi *acer, enum linuwu_sense_thermal_profile profile)
{
	int err;

	if (!acer)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_set_thermal_profile_locked(acer, profile);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_get_supported_thermal_profiles(
	struct acer_wmi *acer, unsigned long *choices)
{
	int err;

	if (!acer || !choices)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_supported_thermal_profiles_locked(
		acer, choices);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_get_lcd_override(struct acer_wmi *acer, int *state)
{
	int err;

	if (!acer || !state)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_lcd_override_locked(acer, state);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_set_lcd_override(struct acer_wmi *acer, bool enable)
{
	int err;

	if (!acer)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_set_lcd_override_locked(acer, enable);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_get_boot_animation_sound(struct acer_wmi *acer,
						 int *state)
{
	int err;

	if (!acer || !state)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_get_boot_animation_sound_locked(acer, state);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_gaming_set_boot_animation_sound(struct acer_wmi *acer,
						 bool enable)
{
	int err;

	if (!acer)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_set_boot_animation_sound_locked(acer,
								  enable);
	mutex_unlock(&acer->lock);
	return err;
}
