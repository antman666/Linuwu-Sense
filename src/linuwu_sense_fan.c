// SPDX-License-Identifier: GPL-2.0
#include <linux/bitfield.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/lockdep.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/unaligned.h>
#include <linux/wmi.h>

#include "linuwu_sense.h"
#include "linuwu_sense_fan.h"
#include "linuwu_sense_feature.h"
#include "linuwu_sense_gaming.h"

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

static int ls_fan_wmi_set_behavior(struct wmi_device *wdev, u64 behavior)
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

	/*
	 * The return status must be zero for the operation to have succeeded.
	 */
	if (FIELD_GET(ACER_GAMING_FAN_BEHAVIOR_STATUS_MASK, result))
		err = -EIO;

out:
	kfree(output.data);
	if (err)
		return err;

	return 0;
}

static int ls_fan_wmi_set_mode(struct wmi_device *wdev, bool cpu_fan,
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

	return ls_fan_wmi_set_behavior(wdev, behavior);
}

static int ls_fan_wmi_get_mode(struct wmi_device *wdev,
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

static int ls_fan_wmi_set_speed(struct wmi_device *wdev,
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

static int ls_fan_wmi_get_speed(struct wmi_device *wdev,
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
 * Fan policy and runtime state are private to this backend. Frontends must
 * use the public internal API below rather than resolving WMI endpoints or
 * manipulating channel state themselves.
 */
struct linuwu_sense_fan_state {
	u8 channels;
	u8 mode_uncertain;
	bool control_stopped;
};

static u8 ls_fan_bit(enum linuwu_sense_fan fan)
{
	if (fan < LINUWU_SENSE_FAN_CPU || fan > LINUWU_SENSE_FAN_GPU)
		return 0;

	return BIT(fan);
}

static struct device *ls_fan_device(struct acer_wmi *acer)
{
	return acer->dev ? acer->dev : acer->parent;
}

static enum linuwu_sense_gaming_sensor
ls_fan_to_sensor(enum linuwu_sense_fan fan)
{
	switch (fan) {
	case LINUWU_SENSE_FAN_CPU:
		return LINUWU_SENSE_GAMING_SENSOR_CPU_FAN_SPEED;
	case LINUWU_SENSE_FAN_GPU:
		return LINUWU_SENSE_GAMING_SENSOR_GPU_FAN_SPEED;
	default:
		return 0;
	}
}

static bool ls_fan_channel_supported_locked(struct acer_wmi *acer,
					    enum linuwu_sense_fan fan)
{
	lockdep_assert_held(&acer->lock);

	return acer->fan && (acer->fan->channels & ls_fan_bit(fan));
}

static void ls_fan_mark_uncertain_locked(struct acer_wmi *acer, u8 channels)
{
	lockdep_assert_held(&acer->lock);

	if (acer->fan)
		acer->fan->mode_uncertain |= channels;
}

static void ls_fan_mark_certain_locked(struct acer_wmi *acer, u8 channels)
{
	lockdep_assert_held(&acer->lock);

	if (acer->fan)
		acer->fan->mode_uncertain &= ~channels;
}

static struct wmi_device *ls_fan_endpoint_locked(struct acer_wmi *acer)
{
	lockdep_assert_held(&acer->lock);

	return linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_GAMING);
}

static int ls_fan_get_mode_locked(struct acer_wmi *acer,
				  enum linuwu_sense_fan fan,
				  enum linuwu_sense_fan_mode *mode)
{
	struct wmi_device *wdev = ls_fan_endpoint_locked(acer);
	u8 bit = ls_fan_bit(fan);
	int err;

	if (!bit || !mode)
		return -EINVAL;
	if (!ls_fan_channel_supported_locked(acer, fan))
		return -EOPNOTSUPP;
	if (!wdev) {
		ls_fan_mark_uncertain_locked(acer, bit);
		return -ENODEV;
	}

	err = ls_fan_wmi_get_mode(wdev, fan, mode);
	if (err)
		ls_fan_mark_uncertain_locked(acer, bit);
	else
		ls_fan_mark_certain_locked(acer, bit);

	return err;
}

static int ls_fan_set_mode_verified_locked(
	struct acer_wmi *acer, struct wmi_device *wdev,
	enum linuwu_sense_fan fan, enum linuwu_sense_fan_mode mode,
	bool *set_verified)
{
	enum linuwu_sense_fan_mode observed_mode;
	u8 bit = ls_fan_bit(fan);
	int set_err;
	int read_err;

	lockdep_assert_held(&acer->lock);

	if (set_verified)
		*set_verified = false;
	if (!bit)
		return -EINVAL;
	if (!ls_fan_channel_supported_locked(acer, fan))
		return -EOPNOTSUPP;
	if (!wdev) {
		ls_fan_mark_uncertain_locked(acer, bit);
		return -ENODEV;
	}

	set_err = ls_fan_wmi_set_mode(wdev,
				      fan == LINUWU_SENSE_FAN_CPU,
				      fan == LINUWU_SENSE_FAN_GPU, mode);
	read_err = ls_fan_wmi_get_mode(wdev, fan, &observed_mode);

	if (!read_err && observed_mode == mode) {
		ls_fan_mark_certain_locked(acer, bit);
		if (!set_err && set_verified)
			*set_verified = true;
		if (set_err)
			dev_dbg(ls_fan_device(acer),
				"fan %d SET returned %d, but readback confirmed mode %d\n",
				fan, set_err, mode);
		return 0;
	}

	ls_fan_mark_uncertain_locked(acer, bit);
	if (set_err)
		return set_err;
	if (read_err)
		return read_err;

	return -EIO;
}

static int ls_fan_set_turbo_locked(struct acer_wmi *acer, bool turbo,
				   u8 *written)
{
	enum linuwu_sense_fan_mode mode = turbo ?
					 LINUWU_SENSE_FAN_MODE_TURBO :
					 LINUWU_SENSE_FAN_MODE_AUTO;
	struct wmi_device *wdev;
	enum linuwu_sense_fan_mode previous[2];
	bool active[2];
	bool set_verified;
	u8 written_mask = 0;
	u8 rollback_mask = 0;
	enum linuwu_sense_fan fan;
	int index;
	int err = 0;
	int ret;
	int rollback;

	lockdep_assert_held(&acer->lock);

	if (written)
		*written = 0;
	if (!linuwu_sense_fan_control_supported(acer))
		return -EOPNOTSUPP;
	if (acer->fan->control_stopped)
		return -ENODEV;

	wdev = ls_fan_endpoint_locked(acer);
	if (!wdev) {
		ls_fan_mark_uncertain_locked(acer, acer->fan->channels);
		return -ENODEV;
	}

	active[0] = ls_fan_channel_supported_locked(acer,
						    LINUWU_SENSE_FAN_CPU);
	active[1] = ls_fan_channel_supported_locked(acer,
						    LINUWU_SENSE_FAN_GPU);

	/* Read every original state before changing either fan. */
	for (index = 0; index < ARRAY_SIZE(active); index++) {
		if (!active[index])
			continue;

		fan = index == 0 ? LINUWU_SENSE_FAN_CPU : LINUWU_SENSE_FAN_GPU;
		ret = ls_fan_wmi_get_mode(wdev, fan, &previous[index]);
		if (ret) {
			ls_fan_mark_uncertain_locked(acer, ls_fan_bit(fan));
			return ret;
		}
		ls_fan_mark_certain_locked(acer, ls_fan_bit(fan));
	}

	/* Attempt each channel independently, retaining partial success. */
	for (index = 0; index < ARRAY_SIZE(active); index++) {
		if (!active[index])
			continue;

		fan = index == 0 ? LINUWU_SENSE_FAN_CPU : LINUWU_SENSE_FAN_GPU;
		ret = ls_fan_set_mode_verified_locked(acer, wdev, fan, mode,
						      &set_verified);
		if (ret) {
			if (!err)
				err = ret;
			/*
			 * A failed WMI SET may still have changed the EC state.
			 */
			rollback_mask |= ls_fan_bit(fan);
		} else {
			if (set_verified)
				written_mask |= ls_fan_bit(fan);
			rollback_mask |= ls_fan_bit(fan);
		}
	}

	/*
	 * A multi-fan request is transactional: undo partial writes on error.
	 */
	if (err) {
		for (index = 0; index < ARRAY_SIZE(active); index++) {
			if (!(rollback_mask & BIT(index)))
				continue;

			fan = index == 0 ? LINUWU_SENSE_FAN_CPU :
					       LINUWU_SENSE_FAN_GPU;
			rollback = ls_fan_set_mode_verified_locked(
				acer, wdev, fan, previous[index], NULL);
			if (rollback &&
			    (acer->fan->mode_uncertain & ls_fan_bit(fan)))
				dev_warn(
					ls_fan_device(acer),
					"failed to confirm %s fan mode restoration: %d (original error: %d)\n",
					index == 0 ? "CPU" : "GPU", rollback,
					err);
		}
	}

	if (!err && written_mask) {
		linuwu_sense_feature_note_fan_write_locked(acer, written_mask);
		if (written)
			*written = written_mask;
	}

	return err;
}

static int ls_fan_restore_mode_locked(struct acer_wmi *acer)
{
	struct wmi_device *wdev;
	u8 channels;
	int err = 0;
	int ret;

	lockdep_assert_held(&acer->lock);
	channels = acer->fan ? acer->fan->channels : 0;

	/*
	 * Restore configured channels even if publication was later disabled.
	 */
	if (!channels)
		return 0;

	wdev = ls_fan_endpoint_locked(acer);
	if (!wdev) {
		ls_fan_mark_uncertain_locked(acer, channels);
		return -ENODEV;
	}

	/* Hand each independently controlled fan back to firmware auto mode. */
	if (channels & ls_fan_bit(LINUWU_SENSE_FAN_CPU)) {
		ret = ls_fan_set_mode_verified_locked(
			acer, wdev, LINUWU_SENSE_FAN_CPU,
			LINUWU_SENSE_FAN_MODE_AUTO, NULL);
		if (ret)
			err = ret;
	}
	if (channels & ls_fan_bit(LINUWU_SENSE_FAN_GPU)) {
		ret = ls_fan_set_mode_verified_locked(
			acer, wdev, LINUWU_SENSE_FAN_GPU,
			LINUWU_SENSE_FAN_MODE_AUTO, NULL);
		if (ret && !err)
			err = ret;
	}

	return err;
}

int linuwu_sense_fan_init(struct acer_wmi *acer)
{
	acer->fan = kzalloc_obj(*acer->fan);
	return acer->fan ? 0 : -ENOMEM;
}

void linuwu_sense_fan_exit(struct acer_wmi *acer)
{
	if (!acer)
		return;

	kfree(acer->fan);
	acer->fan = NULL;
}

int linuwu_sense_fan_probe(struct acer_wmi *acer,
			   struct linuwu_sense_fan_probe *probe)
{
	struct wmi_device *wdev;
	enum linuwu_sense_fan_mode mode;
	u8 speed;
	int first_err = 0;
	int err;
	int fan;

	if (!acer || !probe)
		return -EINVAL;

	memset(probe, 0, sizeof(*probe));
	mutex_lock(&acer->lock);
	wdev = ls_fan_endpoint_locked(acer);
	if (!wdev) {
		mutex_unlock(&acer->lock);
		return -ENODEV;
	}

	for (fan = LINUWU_SENSE_FAN_CPU; fan <= LINUWU_SENSE_FAN_GPU; fan++) {
		err = ls_fan_wmi_get_mode(wdev, fan, &mode);
		if (err) {
			if (!first_err)
				first_err = err;
			continue;
		}

		probe->readable |= BIT(fan);
		err = ls_fan_wmi_get_speed(wdev, fan, &speed);
		if (!err && speed <= 100)
			probe->pwm_readable |= BIT(fan);
	}
	mutex_unlock(&acer->lock);

	if (probe->readable)
		return 0;

	return first_err ? first_err : -EOPNOTSUPP;
}

void linuwu_sense_fan_configure(struct acer_wmi *acer, u8 channels)
{
	if (!acer || !acer->fan)
		return;

	mutex_lock(&acer->lock);
	WRITE_ONCE(acer->fan->channels,
		   channels & (BIT(LINUWU_SENSE_FAN_CPU) |
			       BIT(LINUWU_SENSE_FAN_GPU)));
	mutex_unlock(&acer->lock);
}

bool linuwu_sense_fan_control_supported(const struct acer_wmi *acer)
{
	return acer && acer->fan &&
	       linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_CONTROL) &&
	       READ_ONCE(acer->fan->channels);
}

bool linuwu_sense_fan_channel_supported(const struct acer_wmi *acer,
					enum linuwu_sense_fan fan)
{
	u8 bit = ls_fan_bit(fan);

	return bit && acer && acer->fan &&
	       linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_CONTROL) &&
	       (READ_ONCE(acer->fan->channels) & bit);
}

bool linuwu_sense_fan_rpm_supported(const struct acer_wmi *acer,
				   enum linuwu_sense_fan fan)
{
	enum linuwu_sense_gaming_sensor sensor = ls_fan_to_sensor(fan);

	return sensor &&
	       linuwu_sense_gaming_sensor_is_supported(
		       linuwu_sense_feature_sensor_mask(acer), sensor);
}

int linuwu_sense_fan_get_rpm(struct acer_wmi *acer,
			     enum linuwu_sense_fan fan, long *rpm)
{
	enum linuwu_sense_gaming_sensor sensor = ls_fan_to_sensor(fan);
	long value;
	int err;

	if (!acer || !rpm)
		return -EINVAL;
	if (!sensor)
		return -EINVAL;
	if (!linuwu_sense_fan_rpm_supported(acer, fan))
		return -EOPNOTSUPP;

	mutex_lock(&acer->lock);
	err = linuwu_sense_gaming_read_sensor_locked(acer, sensor, &value);
	mutex_unlock(&acer->lock);
	if (!err)
		*rpm = value;

	return err;
}

int linuwu_sense_fan_get_mode(struct acer_wmi *acer,
			      enum linuwu_sense_fan fan,
			      enum linuwu_sense_fan_mode *mode)
{
	int err;

	if (!acer || !acer->fan)
		return -ENODEV;

	mutex_lock(&acer->lock);
	if (!linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_CONTROL))
		err = -EOPNOTSUPP;
	else
		err = ls_fan_get_mode_locked(acer, fan, mode);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_fan_set_mode(struct acer_wmi *acer,
			      enum linuwu_sense_fan fan,
			      enum linuwu_sense_fan_mode mode)
{
	struct wmi_device *wdev;
	bool verified;
	int err;

	if (!acer || !acer->fan)
		return -ENODEV;

	mutex_lock(&acer->lock);
	if (!linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_CONTROL)) {
		err = -EOPNOTSUPP;
		goto out;
	}
	if (acer->fan->control_stopped) {
		err = -ENODEV;
		goto out;
	}

	wdev = ls_fan_endpoint_locked(acer);
	err = ls_fan_set_mode_verified_locked(acer, wdev, fan, mode,
					      &verified);
	if (!err && verified)
		linuwu_sense_feature_note_fan_write_locked(
			acer, ls_fan_bit(fan));
out:
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_fan_get_pwm(struct acer_wmi *acer,
			     enum linuwu_sense_fan fan, u8 *percentage)
{
	enum linuwu_sense_fan_mode mode;
	struct wmi_device *wdev;
	u8 bit = ls_fan_bit(fan);
	int err;

	if (!acer || !acer->fan)
		return -ENODEV;
	if (!bit || !percentage)
		return -EINVAL;

	mutex_lock(&acer->lock);
	if (!linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_CONTROL) ||
	    !ls_fan_channel_supported_locked(acer, fan)) {
		err = -EOPNOTSUPP;
		goto out;
	}
	wdev = ls_fan_endpoint_locked(acer);
	if (!wdev) {
		ls_fan_mark_uncertain_locked(acer, bit);
		err = -ENODEV;
		goto out;
	}
	if (!(linuwu_sense_feature_fan_pwm_read_mask(acer) & bit)) {
		err = -ENODATA;
		goto out;
	}

	err = ls_fan_get_mode_locked(acer, fan, &mode);
	if (err)
		goto out;
	if (mode != LINUWU_SENSE_FAN_MODE_CUSTOM) {
		err = -ENODATA;
		goto out;
	}

	err = ls_fan_wmi_get_speed(wdev, fan, percentage);
out:
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_fan_set_pwm(struct acer_wmi *acer,
			     enum linuwu_sense_fan fan, int percentage)
{
	enum linuwu_sense_fan_mode previous_mode;
	struct wmi_device *wdev;
	u8 readback;
	u8 bit = ls_fan_bit(fan);
	int restore;
	int err;

	if (!acer || !acer->fan)
		return -ENODEV;
	if (!bit || percentage < 0 || percentage > 100)
		return -EINVAL;

	mutex_lock(&acer->lock);
	if (!linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_CONTROL)) {
		err = -EOPNOTSUPP;
		goto out;
	}
	if (acer->fan->control_stopped) {
		err = -ENODEV;
		goto out;
	}
	if (!ls_fan_channel_supported_locked(acer, fan)) {
		err = -EOPNOTSUPP;
		goto out;
	}

	wdev = ls_fan_endpoint_locked(acer);
	if (!wdev) {
		ls_fan_mark_uncertain_locked(acer, bit);
		err = -ENODEV;
		goto out;
	}

	err = ls_fan_get_mode_locked(acer, fan, &previous_mode);
	if (err)
		goto out;

	/* The duty register only takes effect in manual mode. */
	if (previous_mode != LINUWU_SENSE_FAN_MODE_CUSTOM) {
		err = ls_fan_set_mode_verified_locked(
			acer, wdev, fan, LINUWU_SENSE_FAN_MODE_CUSTOM, NULL);
		if (err) {
			restore = ls_fan_set_mode_verified_locked(
				acer, wdev, fan, previous_mode, NULL);
			if (restore && (acer->fan->mode_uncertain & bit))
				dev_warn(
					ls_fan_device(acer),
					"fan %d mode restoration could not be confirmed "
					"after custom-mode error %d: %d\n",
					fan, err, restore);
			goto out;
		}
	}

	err = ls_fan_wmi_set_speed(wdev, fan, percentage);
	if (err) {
		if (previous_mode != LINUWU_SENSE_FAN_MODE_CUSTOM) {
			restore = ls_fan_set_mode_verified_locked(
				acer, wdev, fan, previous_mode, NULL);
			if (restore && (acer->fan->mode_uncertain & bit))
				dev_warn(
					ls_fan_device(acer),
					"fan %d mode restoration could not be confirmed after pwm error %d: %d\n",
					fan, err, restore);
		}
		goto out;
	}

	linuwu_sense_feature_note_fan_write_locked(acer, bit);
	ls_fan_mark_certain_locked(acer, bit);
	if (!ls_fan_wmi_get_speed(wdev, fan, &readback))
		linuwu_sense_feature_note_fan_pwm_readback_locked(
			acer, bit, readback == percentage ? bit : 0);
out:
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_fan_get_turbo(struct acer_wmi *acer, bool *enabled)
{
	enum linuwu_sense_fan_mode mode;
	struct wmi_device *wdev;
	bool have_fan = false;
	u8 channels;
	int fan;
	int err = 0;

	if (!acer || !acer->fan)
		return -ENODEV;
	if (!enabled)
		return -EINVAL;

	mutex_lock(&acer->lock);
	if (!linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_CONTROL)) {
		err = -EOPNOTSUPP;
		goto out;
	}
	channels = READ_ONCE(acer->fan->channels);
	if (!channels) {
		err = -EOPNOTSUPP;
		goto out;
	}

	wdev = ls_fan_endpoint_locked(acer);
	if (!wdev) {
		ls_fan_mark_uncertain_locked(acer, channels);
		err = -ENODEV;
		goto out;
	}

	*enabled = true;
	for (fan = LINUWU_SENSE_FAN_CPU; fan <= LINUWU_SENSE_FAN_GPU; fan++) {
		if (!(channels & BIT(fan)))
			continue;

		have_fan = true;
		err = ls_fan_get_mode_locked(acer, fan, &mode);
		if (err)
			goto out;
		if (mode != LINUWU_SENSE_FAN_MODE_TURBO)
			*enabled = false;
	}
	if (!have_fan)
		err = -EIO;
out:
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_fan_set_turbo(struct acer_wmi *acer, bool enabled)
{
	int err;

	if (!acer || !acer->fan)
		return -ENODEV;

	mutex_lock(&acer->lock);
	err = ls_fan_set_turbo_locked(acer, enabled, NULL);
	mutex_unlock(&acer->lock);
	return err;
}

int linuwu_sense_fan_start(struct acer_wmi *acer)
{
	int err;

	if (!acer || !acer->fan)
		return -ENODEV;

	mutex_lock(&acer->lock);
	acer->fan->control_stopped = false;
	err = ls_fan_set_turbo_locked(acer, false, NULL);
	mutex_unlock(&acer->lock);

	return err;
}

int linuwu_sense_fan_shutdown(struct acer_wmi *acer)
{
	int err = 0;

	if (!acer || !acer->fan)
		return 0;

	mutex_lock(&acer->lock);
	if (!acer->fan->control_stopped)
		err = ls_fan_restore_mode_locked(acer);
	acer->fan->control_stopped = true;
	mutex_unlock(&acer->lock);

	return err;
}

int linuwu_sense_fan_endpoint_remove_locked(struct acer_wmi *acer)
{
	lockdep_assert_held(&acer->lock);

	if (!acer->fan || acer->fan->control_stopped)
		return 0;

	return ls_fan_restore_mode_locked(acer);
}

u8 linuwu_sense_fan_mode_uncertain_locked(struct acer_wmi *acer)
{
	lockdep_assert_held(&acer->lock);

	return acer->fan ? acer->fan->mode_uncertain : 0;
}
