// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Feature state manager for the Acer Predator/Nitro WMI driver.
 *
 * This file is the sole owner of feature verification state and runtime
 * evidence. Frontends consume the query API instead of inspecting acer_wmi
 * internals.
 */

#include <linux/bitops.h>
#include <linux/kernel.h>
#include <linux/lockdep.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "linuwu_sense.h"
#include "linuwu_sense_feature.h"
#include "linuwu_sense_quirks.h"

struct linuwu_sense_feature_state {
	struct linuwu_sense_feature_snapshot snapshot;
};

static struct linuwu_sense_feature_state *
ls_feature_state(const struct acer_wmi *acer)
{
	return acer ? acer->features : NULL;
}

static int ls_feature_index(u32 feature)
{
	if (!is_power_of_2(feature))
		return -EINVAL;

	return __ffs(feature);
}

int linuwu_sense_features_init(struct acer_wmi *acer, u32 disabled, u32 denied)
{
	struct linuwu_sense_feature_state *features;
	unsigned int i;

	features = kzalloc_obj(*features);
	if (!features)
		return -ENOMEM;

	features->snapshot.disabled = disabled;
	features->snapshot.denied = denied;
	for (i = 0; i < LS_FEAT_COUNT; i++)
		features->snapshot.state[i] = LS_PROBE_NOT_PROBED;

	acer->features = features;
	return 0;
}

void linuwu_sense_features_exit(struct acer_wmi *acer)
{
	if (!acer)
		return;

	kfree(acer->features);
	acer->features = NULL;
}

void linuwu_sense_feature_set_endpoints(struct acer_wmi *acer,
					unsigned long present,
					unsigned long required)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	if (!features)
		return;

	mutex_lock(&acer->lock);
	WRITE_ONCE(features->snapshot.endpoints_present, present);
	WRITE_ONCE(features->snapshot.endpoints_required, required);
	mutex_unlock(&acer->lock);
}

void linuwu_sense_feature_set_endpoints_required(struct acer_wmi *acer,
						 unsigned long required)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	if (!features)
		return;

	mutex_lock(&acer->lock);
	WRITE_ONCE(features->snapshot.endpoints_required, required);
	mutex_unlock(&acer->lock);
}

unsigned long linuwu_sense_feature_endpoints_present(
	const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ? READ_ONCE(features->snapshot.endpoints_present) : 0;
}

unsigned long linuwu_sense_feature_endpoints_required(
	const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ? READ_ONCE(features->snapshot.endpoints_required) : 0;
}

bool linuwu_sense_feature_is_disabled(const struct acer_wmi *acer,
				      u32 feature)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features && (READ_ONCE(features->snapshot.disabled) & feature);
}

bool linuwu_sense_feature_is_effective(const struct acer_wmi *acer,
				       u32 feature)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features && (READ_ONCE(features->snapshot.effective) & feature);
}

u32 linuwu_sense_feature_effective_mask(const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ? READ_ONCE(features->snapshot.effective) : 0;
}

u32 linuwu_sense_feature_available_mask(const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ? READ_ONCE(features->snapshot.available) : 0;
}

u32 linuwu_sense_feature_disabled_mask(const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ? READ_ONCE(features->snapshot.disabled) : 0;
}

u32 linuwu_sense_feature_denied_mask(const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ? READ_ONCE(features->snapshot.denied) : 0;
}

u64 linuwu_sense_feature_sensor_mask(const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	if (!features ||
	    !linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_TACH))
		return 0;

	return READ_ONCE(features->snapshot.evidence.sensors);
}

u8 linuwu_sense_feature_fan_read_mask(const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ? READ_ONCE(features->snapshot.evidence.fan_read) : 0;
}

u8 linuwu_sense_feature_fan_pwm_read_mask(const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ? READ_ONCE(features->snapshot.evidence.fan_pwm_read) : 0;
}

bool linuwu_sense_feature_keyboard_backlight_readable(
	const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features &&
	       READ_ONCE(features->snapshot.evidence.keyboard_backlight_read);
}

u8 linuwu_sense_feature_keyboard_zone_read_mask(
	const struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	return features ?
		       READ_ONCE(features->snapshot.evidence.keyboard_zone_read) :
		       0;
}

bool linuwu_sense_feature_has_interface(const struct acer_wmi *acer,
					enum linuwu_sense_interface interface)
{
	if (!acer || !acer->quirks)
		return false;

	switch (interface) {
	case LS_INTERFACE_PREDATOR_SENSE:
		return acer->quirks->predator_v4;
	case LS_INTERFACE_NITRO_SENSE:
		return acer->quirks->nitro_sense;
	case LS_INTERFACE_NITRO_SENSE_V4:
		return acer->quirks->nitro_v4;
	default:
		return false;
	}
}

void linuwu_sense_feature_set_evidence(
	struct acer_wmi *acer, u32 feature,
	const struct linuwu_sense_evidence *evidence)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	struct linuwu_sense_evidence *stored;

	if (!features || !evidence)
		return;

	mutex_lock(&acer->lock);
	stored = &features->snapshot.evidence;
	switch (feature) {
	case LS_FEAT_FAN_TACH:
		WRITE_ONCE(stored->sensors, evidence->sensors);
		break;
	case LS_FEAT_FAN_CONTROL:
		WRITE_ONCE(stored->fan_read, evidence->fan_read);
		WRITE_ONCE(stored->fan_pwm_read, evidence->fan_pwm_read);
		break;
	case LS_FEAT_THERMAL_PROFILE:
		WRITE_ONCE(stored->profiles, evidence->profiles);
		break;
	case LS_FEAT_KEYBOARD_4ZONE:
		WRITE_ONCE(stored->keyboard_backlight_read,
			   evidence->keyboard_backlight_read);
		WRITE_ONCE(stored->keyboard_zone_read,
			   evidence->keyboard_zone_read);
		break;
	case LS_FEAT_BATTERY_HEALTH:
	case LS_FEAT_BATTERY_CALIBRATION:
		WRITE_ONCE(stored->battery_read,
			   READ_ONCE(stored->battery_read) | evidence->battery_read);
		break;
	default:
		break;
	}
	mutex_unlock(&acer->lock);
}

void linuwu_sense_feature_record_probe(struct acer_wmi *acer, u32 feature,
				       int err)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	struct linuwu_sense_feature_snapshot *snapshot;
	u32 available;
	u32 read_ok;
	int index = ls_feature_index(feature);

	if (!features || index < 0 || index >= LS_FEAT_COUNT)
		return;

	mutex_lock(&acer->lock);
	snapshot = &features->snapshot;
	snapshot->last_err[index] = err;
	available = READ_ONCE(snapshot->available);
	read_ok = READ_ONCE(snapshot->read_ok);
	if (!err) {
		snapshot->state[index] = LS_PROBE_SUPPORTED;
		WRITE_ONCE(snapshot->read_ok, read_ok | feature);
		WRITE_ONCE(snapshot->available, available | feature);
	} else {
		WRITE_ONCE(snapshot->available, available & ~feature);
		WRITE_ONCE(snapshot->read_ok, read_ok & ~feature);
		if (err == -ENODEV)
			snapshot->state[index] = LS_PROBE_DEFERRED;
		else if (err == -EOPNOTSUPP)
			snapshot->state[index] = LS_PROBE_UNSUPPORTED;
		else
			snapshot->state[index] = LS_PROBE_INCONCLUSIVE;
	}
	mutex_unlock(&acer->lock);
}

void linuwu_sense_feature_record_denied(struct acer_wmi *acer, u32 feature)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	struct linuwu_sense_feature_snapshot *snapshot;
	u32 available;
	u32 read_ok;
	int index = ls_feature_index(feature);

	if (!features || index < 0 || index >= LS_FEAT_COUNT)
		return;

	mutex_lock(&acer->lock);
	snapshot = &features->snapshot;
	snapshot->state[index] = LS_PROBE_UNSUPPORTED;
	snapshot->last_err[index] = -EOPNOTSUPP;
	available = READ_ONCE(snapshot->available);
	read_ok = READ_ONCE(snapshot->read_ok);
	WRITE_ONCE(snapshot->read_ok, read_ok | feature);
	WRITE_ONCE(snapshot->available, available & ~feature);
	mutex_unlock(&acer->lock);
}

void linuwu_sense_feature_record_deferred(struct acer_wmi *acer,
					  u32 feature)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	struct linuwu_sense_feature_snapshot *snapshot;
	u32 available;
	u32 effective;
	u32 read_ok;
	int index = ls_feature_index(feature);

	if (!features || index < 0 || index >= LS_FEAT_COUNT)
		return;

	mutex_lock(&acer->lock);
	snapshot = &features->snapshot;
	snapshot->state[index] = LS_PROBE_DEFERRED;
	snapshot->last_err[index] = -ENODEV;
	available = READ_ONCE(snapshot->available);
	effective = READ_ONCE(snapshot->effective);
	read_ok = READ_ONCE(snapshot->read_ok);
	WRITE_ONCE(snapshot->available, available & ~feature);
	WRITE_ONCE(snapshot->read_ok, read_ok & ~feature);
	WRITE_ONCE(snapshot->effective, effective & ~feature);
	mutex_unlock(&acer->lock);
}

void linuwu_sense_feature_update_effective(struct acer_wmi *acer)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	u32 available;
	u32 disabled;

	if (!features)
		return;

	mutex_lock(&acer->lock);
	available = READ_ONCE(features->snapshot.available);
	disabled = READ_ONCE(features->snapshot.disabled);
	available &= ~disabled;
	WRITE_ONCE(features->snapshot.available, available);
	WRITE_ONCE(features->snapshot.effective, available);
	mutex_unlock(&acer->lock);
}

void linuwu_sense_feature_publish_failed(struct acer_wmi *acer,
					 u32 feature, int err)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	int index = ls_feature_index(feature);

	if (!features)
		return;

	mutex_lock(&acer->lock);
	WRITE_ONCE(features->snapshot.effective,
		   READ_ONCE(features->snapshot.effective) & ~feature);
	if (index >= 0 && index < LS_FEAT_COUNT)
		features->snapshot.publish_err[index] = err;
	mutex_unlock(&acer->lock);
}

void linuwu_sense_feature_note_write_locked(struct acer_wmi *acer,
					    u32 feature)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	lockdep_assert_held(&acer->lock);
	if (features)
		WRITE_ONCE(features->snapshot.write_ok,
			   READ_ONCE(features->snapshot.write_ok) | feature);
}

void linuwu_sense_feature_note_fan_write_locked(struct acer_wmi *acer,
						u8 channels)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	lockdep_assert_held(&acer->lock);
	if (!features)
		return;

	WRITE_ONCE(features->snapshot.evidence.fan_write,
		   READ_ONCE(features->snapshot.evidence.fan_write) | channels);
	WRITE_ONCE(features->snapshot.write_ok,
		   READ_ONCE(features->snapshot.write_ok) | LS_FEAT_FAN_CONTROL);
}

void linuwu_sense_feature_note_fan_pwm_readback_locked(
	struct acer_wmi *acer, u8 channels, u8 matched)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	lockdep_assert_held(&acer->lock);
	if (!features)
		return;

	WRITE_ONCE(features->snapshot.evidence.fan_pwm_read,
		   READ_ONCE(features->snapshot.evidence.fan_pwm_read) | channels);
	WRITE_ONCE(features->snapshot.evidence.fan_pwm_write_readback,
		   READ_ONCE(features->snapshot.evidence.fan_pwm_write_readback) |
			   matched);
}

void linuwu_sense_feature_snapshot_locked(
	struct acer_wmi *acer,
	struct linuwu_sense_feature_snapshot *snapshot)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	lockdep_assert_held(&acer->lock);
	if (!snapshot)
		return;

	if (features)
		*snapshot = features->snapshot;
	else
		memset(snapshot, 0, sizeof(*snapshot));
}
