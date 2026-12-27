// SPDX-License-Identifier: GPL-2.0
#include <linux/bitfield.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/lockdep.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/types.h>
#include <linux/unaligned.h>
#include <linux/wmi.h>

#include "linuwu_sense.h"
#include "linuwu_sense_fan.h"

#define ACER_WMID_SET_GAMING_FAN_BEHAVIOR_METHODID 14
#define ACER_WMID_GET_GAMING_FAN_BEHAVIOR_METHODID 15
#define ACER_WMID_SET_GAMING_FAN_SPEED_METHODID 16
#define ACER_WMID_GET_GAMING_FAN_SPEED_METHODID 17

#define ACER_GAMING_FAN_BEHAVIOR_CPU BIT(0)
#define ACER_GAMING_FAN_BEHAVIOR_GPU BIT(3)

#define ACER_GAMING_FAN_BEHAVIOR_STATUS_MASK GENMASK_ULL(7, 0)
#define ACER_GAMING_FAN_BEHAVIOR_ID_MASK GENMASK_ULL(15, 0)
#define ACER_GAMING_FAN_BEHAVIOR_SET_CPU_MODE_MASK GENMASK(17, 16)
#define ACER_GAMING_FAN_BEHAVIOR_SET_GPU_MODE_MASK GENMASK(23, 22)
#define ACER_GAMING_FAN_BEHAVIOR_GET_CPU_MODE_MASK GENMASK(9, 8)
#define ACER_GAMING_FAN_BEHAVIOR_GET_GPU_MODE_MASK GENMASK(15, 14)

#define ACER_GAMING_FAN_SPEED_STATUS_MASK GENMASK_ULL(7, 0)
#define ACER_GAMING_FAN_SPEED_ID_MASK GENMASK_ULL(7, 0)
#define ACER_GAMING_FAN_SPEED_VALUE_MASK GENMASK_ULL(15, 8)

#define ACER_GAMING_FAN_SPEED_CPU_ID 0x01
#define ACER_GAMING_FAN_SPEED_GPU_ID 0x04

static int linuwu_sense_fan_set_behavior(struct wmi_device *wdev, u64 behavior)
{
	struct wmi_buffer input = {
		.length = sizeof(behavior),
		.data = &behavior,
	};
	struct wmi_buffer output = {};
	u64 result;
	int err;

	if (!wdev)
		return -ENODEV;

	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_SET_GAMING_FAN_BEHAVIOR_METHODID,
				   &input, &output, sizeof(result));
	if (err)
		goto out;
	if (!output.data || output.length < sizeof(result)) {
		err = -EIO;
		goto out;
	}

	result = get_unaligned_le64(output.data);

	/* The return status must be zero for the operation to have succeeded. */
	if (FIELD_GET(ACER_GAMING_FAN_BEHAVIOR_STATUS_MASK, result))
		err = -EIO;

out:
	kfree(output.data);
	if (err)
		return err;

	return 0;
}

int linuwu_sense_fan_set_mode(struct wmi_device *wdev, bool cpu_fan,
			      bool gpu_fan, enum linuwu_sense_fan_mode fan_mode)
{
	u16 fan_bitmap = 0;
	u64 behavior = 0;

	if (!cpu_fan && !gpu_fan)
		return -EINVAL;

	if (fan_mode < LINUWU_SENSE_FAN_MODE_AUTO ||
	    fan_mode > LINUWU_SENSE_FAN_MODE_CUSTOM)
		return -EINVAL;

	if (cpu_fan)
		fan_bitmap |= ACER_GAMING_FAN_BEHAVIOR_CPU;
	if (gpu_fan)
		fan_bitmap |= ACER_GAMING_FAN_BEHAVIOR_GPU;

	behavior |= FIELD_PREP(ACER_GAMING_FAN_BEHAVIOR_ID_MASK, fan_bitmap);
	if (cpu_fan)
		behavior |= FIELD_PREP(
			ACER_GAMING_FAN_BEHAVIOR_SET_CPU_MODE_MASK, fan_mode);
	if (gpu_fan)
		behavior |= FIELD_PREP(
			ACER_GAMING_FAN_BEHAVIOR_SET_GPU_MODE_MASK, fan_mode);

	return linuwu_sense_fan_set_behavior(wdev, behavior);
}

int linuwu_sense_fan_get_mode(struct wmi_device *wdev,
			      enum linuwu_sense_fan fan,
			      enum linuwu_sense_fan_mode *fan_mode)
{
	struct wmi_buffer input = {};
	struct wmi_buffer output = {};
	u64 input_value;
	u64 result;
	unsigned int mode;
	int err;

	if (!wdev)
		return -ENODEV;

	if (!fan_mode)
		return -EINVAL;

	switch (fan) {
	case LINUWU_SENSE_FAN_CPU:
		input_value = FIELD_PREP(ACER_GAMING_FAN_BEHAVIOR_ID_MASK,
					 ACER_GAMING_FAN_BEHAVIOR_CPU);
		break;
	case LINUWU_SENSE_FAN_GPU:
		input_value = FIELD_PREP(ACER_GAMING_FAN_BEHAVIOR_ID_MASK,
					 ACER_GAMING_FAN_BEHAVIOR_GPU);
		break;
	default:
		return -EINVAL;
	}

	input.length = sizeof(input_value);
	input.data = &input_value;

	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_GET_GAMING_FAN_BEHAVIOR_METHODID,
				   &input, &output, sizeof(result));
	if (err)
		goto out;
	if (!output.data || output.length < sizeof(result)) {
		err = -EIO;
		goto out;
	}

	result = get_unaligned_le64(output.data);

	if (FIELD_GET(ACER_GAMING_FAN_BEHAVIOR_STATUS_MASK, result))
		err = -EIO;
	if (err)
		goto out;

	if (fan == LINUWU_SENSE_FAN_CPU)
		mode = FIELD_GET(ACER_GAMING_FAN_BEHAVIOR_GET_CPU_MODE_MASK,
				 result);
	else
		mode = FIELD_GET(ACER_GAMING_FAN_BEHAVIOR_GET_GPU_MODE_MASK,
				 result);

	if (mode < LINUWU_SENSE_FAN_MODE_AUTO ||
	    mode > LINUWU_SENSE_FAN_MODE_CUSTOM) {
		err = -EIO;
		goto out;
	}

	*fan_mode = mode;
	err = 0;
out:
	kfree(output.data);
	return err;
}

int linuwu_sense_fan_set_speed(struct wmi_device *wdev,
			       enum linuwu_sense_fan fan, int percentage)
{
	struct wmi_buffer input = {};
	struct wmi_buffer output = {};
	u64 input_value = 0;
	u64 result;
	u8 fan_id;
	int err;

	if (!wdev)
		return -ENODEV;

	if (percentage < 0 || percentage > 100)
		return -EINVAL;

	switch (fan) {
	case LINUWU_SENSE_FAN_CPU:
		fan_id = ACER_GAMING_FAN_SPEED_CPU_ID;
		break;
	case LINUWU_SENSE_FAN_GPU:
		fan_id = ACER_GAMING_FAN_SPEED_GPU_ID;
		break;
	default:
		return -EINVAL;
	}

	input_value |= FIELD_PREP(ACER_GAMING_FAN_SPEED_ID_MASK, fan_id);
	input_value |= FIELD_PREP(ACER_GAMING_FAN_SPEED_VALUE_MASK, percentage);
	input.length = sizeof(input_value);
	input.data = &input_value;

	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_SET_GAMING_FAN_SPEED_METHODID,
				   &input, &output, sizeof(result));
	if (err)
		goto out;
	if (!output.data || output.length < sizeof(result)) {
		err = -EIO;
		goto out;
	}

	result = get_unaligned_le64(output.data);

	switch (FIELD_GET(ACER_GAMING_FAN_SPEED_STATUS_MASK, result)) {
	case 0x00:
		err = 0;
		break;
	case 0x01:
		err = -ENOENT;
		break;
	case 0x02:
		err = -EINVAL;
		break;
	default:
		err = -EIO;
		break;
	}

out:
	kfree(output.data);
	return err;
}

int linuwu_sense_fan_get_speed(struct wmi_device *wdev,
			       enum linuwu_sense_fan fan, u8 *percentage)
{
	struct wmi_buffer input = {};
	struct wmi_buffer output = {};
	u32 input_value;
	u64 result;
	u8 fan_id;
	int err;

	if (!wdev)
		return -ENODEV;

	if (!percentage)
		return -EINVAL;

	switch (fan) {
	case LINUWU_SENSE_FAN_CPU:
		fan_id = ACER_GAMING_FAN_SPEED_CPU_ID;
		break;
	case LINUWU_SENSE_FAN_GPU:
		fan_id = ACER_GAMING_FAN_SPEED_GPU_ID;
		break;
	default:
		return -EINVAL;
	}

	input_value = FIELD_PREP(ACER_GAMING_FAN_SPEED_ID_MASK, fan_id);
	input.length = sizeof(input_value);
	input.data = &input_value;

	err = wmidev_invoke_method(wdev, 0,
				   ACER_WMID_GET_GAMING_FAN_SPEED_METHODID,
				   &input, &output, sizeof(result));
	if (err)
		goto out;
	if (!output.data || output.length < sizeof(result)) {
		err = -EIO;
		goto out;
	}

	result = get_unaligned_le64(output.data);

	if (FIELD_GET(ACER_GAMING_FAN_SPEED_STATUS_MASK, result)) {
		err = -EIO;
		goto out;
	}

	*percentage = FIELD_GET(ACER_GAMING_FAN_SPEED_VALUE_MASK, result);
	if (*percentage > 100) {
		err = -EIO;
		goto out;
	}

	err = 0;
out:
	kfree(output.data);
	return err;
}


/*
 * The PHN16-71 exposes two independently addressable fans. Keep the policy
 * for the pair here rather than in the WMI instance/lifecycle core.
 */
bool linuwu_sense_fan_control_supported(const struct acer_wmi *acer)
{
	return (acer->capability & ACER_CAP_TURBO_FAN) &&
	       (acer->fan.cpu_control || acer->fan.gpu_control);
}

int linuwu_sense_fan_set_mode_verified_locked(
	struct acer_wmi *acer, struct wmi_device *wdev,
	enum linuwu_sense_fan fan, enum linuwu_sense_fan_mode mode,
	bool *set_verified)
{
	enum linuwu_sense_fan_mode observed_mode;
	u8 bit = BIT(fan);
	int set_err;
	int read_err;

	lockdep_assert_held(&acer->lock);

	if (set_verified)
		*set_verified = false;

	if (!wdev) {
		acer->fan.mode_uncertain |= bit;
		return -ENODEV;
	}

	set_err = linuwu_sense_fan_set_mode(wdev,
					    fan == LINUWU_SENSE_FAN_CPU,
					    fan == LINUWU_SENSE_FAN_GPU, mode);
	read_err = linuwu_sense_fan_get_mode(wdev, fan, &observed_mode);

	if (!read_err && observed_mode == mode) {
		acer->fan.mode_uncertain &= ~bit;
		if (!set_err && set_verified)
			*set_verified = true;
		if (set_err)
			dev_dbg(acer->dev,
				"fan %d SET returned %d, but readback confirmed mode %d\n",
				fan, set_err, mode);
		return 0;
	}

	acer->fan.mode_uncertain |= bit;
	if (set_err)
		return set_err;
	if (read_err)
		return read_err;

	return -EIO;
}

int linuwu_sense_fan_set_turbo_mode_locked(struct acer_wmi *acer, bool turbo,
					   u8 *written)
{
	enum linuwu_sense_fan_mode mode = turbo ? LINUWU_SENSE_FAN_MODE_TURBO :
						  LINUWU_SENSE_FAN_MODE_AUTO;
	struct wmi_device *wdev;
	u8 mask = 0;
	u8 rollback_mask = 0;
	enum linuwu_sense_fan_mode previous[2];
	bool active[2] = {
		acer->fan.cpu_control,
		acer->fan.gpu_control,
	};
	enum linuwu_sense_fan fan;
	int index;
	int err = 0;
	int ret;
	int rollback;
	bool set_verified;

	lockdep_assert_held(&acer->lock);

	if (written)
		*written = 0;

	if (!linuwu_sense_fan_control_supported(acer))
		return -EOPNOTSUPP;
	if (acer->fan.control_stopped)
		return -ENODEV;

	wdev = linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_GAMING);
	if (!wdev) {
		if (acer->fan.cpu_control)
			acer->fan.mode_uncertain |= BIT(LINUWU_SENSE_FAN_CPU);
		if (acer->fan.gpu_control)
			acer->fan.mode_uncertain |= BIT(LINUWU_SENSE_FAN_GPU);
		return -ENODEV;
	}

	/* Read every original state before changing either fan. */
	for (index = 0; index < ARRAY_SIZE(active); index++) {
		if (!active[index])
			continue;

		fan = index == 0 ? LINUWU_SENSE_FAN_CPU : LINUWU_SENSE_FAN_GPU;
		ret = linuwu_sense_fan_get_mode(wdev, fan, &previous[index]);
		if (ret) {
			acer->fan.mode_uncertain |= BIT(fan);
			return ret;
		}
		acer->fan.mode_uncertain &= ~BIT(fan);
	}

	/* Attempt each channel independently, retaining partial success. */
	for (index = 0; index < ARRAY_SIZE(active); index++) {
		if (!active[index])
			continue;

		fan = index == 0 ? LINUWU_SENSE_FAN_CPU : LINUWU_SENSE_FAN_GPU;
		ret = linuwu_sense_fan_set_mode_verified_locked(
			acer, wdev, fan, mode, &set_verified);
		if (ret) {
			if (!err)
				err = ret;
			/* A failed WMI SET may still have changed the EC state. */
			rollback_mask |= BIT(fan);
		} else {
			if (set_verified)
				mask |= BIT(fan);
			rollback_mask |= BIT(fan);
		}
	}

	/* A multi-fan request is transactional: undo partial writes on error. */
	if (err) {
		for (index = 0; index < ARRAY_SIZE(active); index++) {
			if (!(rollback_mask & BIT(index)))
				continue;

			fan = index == 0 ? LINUWU_SENSE_FAN_CPU :
					   LINUWU_SENSE_FAN_GPU;
			rollback = linuwu_sense_fan_set_mode_verified_locked(
				acer, wdev, fan, previous[index], NULL);
			if (rollback && (acer->fan.mode_uncertain & BIT(fan)))
				dev_warn(
					acer->dev,
					"failed to confirm %s fan mode restoration: %d (original error: %d)\n",
					index == 0 ? "CPU" : "GPU", rollback,
					err);
		}
	}

	if (written && !err)
		*written = mask;

	return err;
}

int linuwu_sense_fan_restore_mode_locked(struct acer_wmi *acer)
{
	struct wmi_device *wdev;
	int err = 0;
	int ret;

	lockdep_assert_held(&acer->lock);

	if (!linuwu_sense_fan_control_supported(acer))
		return 0;

	wdev = linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_GAMING);
	if (!wdev) {
		if (acer->fan.cpu_control)
			acer->fan.mode_uncertain |= BIT(LINUWU_SENSE_FAN_CPU);
		if (acer->fan.gpu_control)
			acer->fan.mode_uncertain |= BIT(LINUWU_SENSE_FAN_GPU);
		return -ENODEV;
	}

	/* Hand each independently controlled fan back to firmware auto mode. */
	if (acer->fan.cpu_control) {
		ret = linuwu_sense_fan_set_mode_verified_locked(
			acer, wdev, LINUWU_SENSE_FAN_CPU,
			LINUWU_SENSE_FAN_MODE_AUTO, NULL);
		if (ret)
			err = ret;
	}
	if (acer->fan.gpu_control) {
		ret = linuwu_sense_fan_set_mode_verified_locked(
			acer, wdev, LINUWU_SENSE_FAN_GPU,
			LINUWU_SENSE_FAN_MODE_AUTO, NULL);
		if (ret && !err)
			err = ret;
	}

	return err;
}
