// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Feature state manager for the Acer Predator/Nitro WMI driver.
 *
 * This file is the sole owner of feature verification state and runtime
 * evidence. Frontends consume the query API instead of inspecting acer_wmi
 * internals.
 */

#include <linux/bitops.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/lockdep.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "linuwu_sense.h"
#include "linuwu_sense_apge.h"
#include "linuwu_sense_battery.h"
#include "linuwu_sense_fan.h"
#include "linuwu_sense_feature.h"
#include "linuwu_sense_gaming.h"
#include "linuwu_sense_keyboard.h"

#define LS_EP(guid) BIT(guid)

struct linuwu_sense_feature_desc {
	struct linuwu_sense_feature_info info;
	int (*verify)(struct acer_wmi *acer,
		      struct linuwu_sense_evidence *evidence);
};

static int ls_probe_fan_tach(struct acer_wmi *acer,
			     struct linuwu_sense_evidence *evidence);
static int ls_probe_fan_control(struct acer_wmi *acer,
				struct linuwu_sense_evidence *evidence);
static int ls_probe_thermal_profile(struct acer_wmi *acer,
				    struct linuwu_sense_evidence *evidence);
static int ls_probe_keyboard_4zone(struct acer_wmi *acer,
				   struct linuwu_sense_evidence *evidence);
static int ls_probe_battery_health(struct acer_wmi *acer,
				   struct linuwu_sense_evidence *evidence);
static int ls_probe_battery_calibration(struct acer_wmi *acer,
					struct linuwu_sense_evidence *evidence);
static int ls_probe_usb_charging(struct acer_wmi *acer,
				 struct linuwu_sense_evidence *evidence);
static int ls_probe_backlight_timeout(struct acer_wmi *acer,
				      struct linuwu_sense_evidence *evidence);
static int ls_probe_boot_animation(struct acer_wmi *acer,
				   struct linuwu_sense_evidence *evidence);
static int ls_probe_lcd_override(struct acer_wmi *acer,
				 struct linuwu_sense_evidence *evidence);

static const struct linuwu_sense_feature_desc linuwu_sense_features[] = {
	{
		.info = {
			.name = "fan_tach",
			.bit = LS_FEAT_FAN_TACH,
			.requires = LS_EP(ACER_WMI_GUID_WMID_GAMING),
		},
		.verify = ls_probe_fan_tach,
	},
	{
		.info = {
			.name = "fan_control",
			.bit = LS_FEAT_FAN_CONTROL,
			.requires = LS_EP(ACER_WMI_GUID_WMID_GAMING),
		},
		.verify = ls_probe_fan_control,
	},
	{
		.info = {
			.name = "thermal_profile",
			.bit = LS_FEAT_THERMAL_PROFILE,
			.requires = LS_EP(ACER_WMI_GUID_WMID_GAMING),
		},
		.verify = ls_probe_thermal_profile,
	},
	{
		.info = {
			.name = "keyboard_4zone",
			.bit = LS_FEAT_KEYBOARD_4ZONE,
			.requires = LS_EP(ACER_WMI_GUID_WMID_GAMING),
		},
		.verify = ls_probe_keyboard_4zone,
	},
	{
		.info = {
			.name = "battery_health",
			.bit = LS_FEAT_BATTERY_HEALTH,
			.requires = LS_EP(ACER_WMI_GUID_WMID_BATTERY),
		},
		.verify = ls_probe_battery_health,
	},
	{
		.info = {
			.name = "battery_calibration",
			.bit = LS_FEAT_BATTERY_CALIBRATION,
			.requires = LS_EP(ACER_WMI_GUID_WMID_BATTERY),
		},
		.verify = ls_probe_battery_calibration,
	},
	{
		.info = {
			.name = "usb_charging",
			.bit = LS_FEAT_USB_CHARGING,
			.requires = LS_EP(ACER_WMI_GUID_WMID_APGE),
		},
		.verify = ls_probe_usb_charging,
	},
	{
		.info = {
			.name = "backlight_timeout",
			.bit = LS_FEAT_BACKLIGHT_TIMEOUT,
			.requires = LS_EP(ACER_WMI_GUID_WMID_APGE),
		},
		.verify = ls_probe_backlight_timeout,
	},
	{
		.info = {
			.name = "boot_animation",
			.bit = LS_FEAT_BOOT_ANIMATION,
			.requires = LS_EP(ACER_WMI_GUID_WMID_GAMING),
		},
		.verify = ls_probe_boot_animation,
	},
	{
		.info = {
			.name = "lcd_override",
			.bit = LS_FEAT_LCD_OVERRIDE,
			.requires = LS_EP(ACER_WMI_GUID_WMID_GAMING),
		},
		.verify = ls_probe_lcd_override,
	},
};

unsigned int linuwu_sense_feature_count(void)
{
	return ARRAY_SIZE(linuwu_sense_features);
}

const struct linuwu_sense_feature_info *
linuwu_sense_feature_get_info(unsigned int index)
{
	if (index >= ARRAY_SIZE(linuwu_sense_features))
		return NULL;

	return &linuwu_sense_features[index].info;
}

int linuwu_sense_feature_lookup(const char *name, u32 *feature)
{
	unsigned int i;

	if (!name || !feature)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(linuwu_sense_features); i++) {
		if (!strcmp(name, linuwu_sense_features[i].info.name)) {
			*feature = linuwu_sense_features[i].info.bit;
			return 0;
		}
	}

	return -ENOENT;
}

int linuwu_sense_feature_index(u32 feature)
{
	if (!is_power_of_2(feature))
		return -EINVAL;

	return __ffs(feature);
}

static unsigned long ls_required_endpoints(u32 requested)
{
	unsigned long required = 0;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(linuwu_sense_features); i++) {
		const struct linuwu_sense_feature_info *info =
			&linuwu_sense_features[i].info;

		if (requested & info->bit)
			required |= info->requires;
	}

	return required;
}

struct linuwu_sense_feature_state {
	struct linuwu_sense_feature_snapshot snapshot;
};

static struct linuwu_sense_feature_state *
ls_feature_state(const struct acer_wmi *acer)
{
	return acer ? acer->features : NULL;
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

static void linuwu_sense_feature_set_endpoints_required(struct acer_wmi *acer,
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

	return features ?
		       READ_ONCE(features->snapshot.evidence.fan_pwm_read) :
		       0;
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
		       READ_ONCE(
			       features->snapshot.evidence.keyboard_zone_read) :
		       0;
}

static void linuwu_sense_feature_set_evidence(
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
			   READ_ONCE(stored->battery_read) |
				   evidence->battery_read);
		break;
	default:
		break;
	}
	mutex_unlock(&acer->lock);
}

static void linuwu_sense_feature_record_probe(
	struct acer_wmi *acer, u32 feature, int err)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	struct linuwu_sense_feature_snapshot *snapshot;
	u32 available;
	u32 read_ok;
	int index = linuwu_sense_feature_index(feature);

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

static void linuwu_sense_feature_record_denied(
	struct acer_wmi *acer, u32 feature)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	struct linuwu_sense_feature_snapshot *snapshot;
	u32 available;
	u32 read_ok;
	int index = linuwu_sense_feature_index(feature);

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

static void linuwu_sense_feature_record_deferred(struct acer_wmi *acer,
					  u32 feature)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);
	struct linuwu_sense_feature_snapshot *snapshot;
	u32 available;
	u32 effective;
	u32 read_ok;
	int index = linuwu_sense_feature_index(feature);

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

static void linuwu_sense_feature_update_effective(struct acer_wmi *acer)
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
	int index = linuwu_sense_feature_index(feature);

	if (!features)
		return;

	mutex_lock(&acer->lock);
	WRITE_ONCE(features->snapshot.effective,
		   READ_ONCE(features->snapshot.effective) & ~feature);
	if (index >= 0 && index < LS_FEAT_COUNT)
		features->snapshot.publish_err[index] = err;
	mutex_unlock(&acer->lock);
}

void linuwu_sense_feature_note_write(struct acer_wmi *acer, u32 feature)
{
	if (!acer)
		return;

	mutex_lock(&acer->lock);
	linuwu_sense_feature_note_write_locked(acer, feature);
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
		   READ_ONCE(features->snapshot.write_ok) |
			   LS_FEAT_FAN_CONTROL);
}

void linuwu_sense_feature_note_fan_pwm_readback_locked(
	struct acer_wmi *acer, u8 channels, u8 matched)
{
	struct linuwu_sense_feature_state *features = ls_feature_state(acer);

	lockdep_assert_held(&acer->lock);
	if (!features)
		return;

	WRITE_ONCE(features->snapshot.evidence.fan_pwm_read,
		   READ_ONCE(features->snapshot.evidence.fan_pwm_read) |
			   channels);
	WRITE_ONCE(features->snapshot.evidence.fan_pwm_write_readback,
		   READ_ONCE(
			   features->snapshot.evidence.fan_pwm_write_readback) |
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

static void ls_verify_record(struct acer_wmi *acer,
			     const struct linuwu_sense_feature_desc *feature,
			     int err)
{
	linuwu_sense_feature_record_probe(acer, feature->info.bit, err);

	if (!err) {
		linuwu_sense_dbg(acer->parent,
				 "feature %s: verification succeeded\n",
				 feature->info.name);
		return;
	}

	if (err == -EOPNOTSUPP) {
		linuwu_sense_dbg(acer->parent,
				 "feature %s: not supported by the firmware\n",
				 feature->info.name);
	} else if (err == -ENODEV) {
		dev_warn(
			acer->parent,
			"feature %s: required endpoint disappeared during verification\n",
			feature->info.name);
	} else {
		dev_warn(
			acer->parent,
			"feature %s: verification inconclusive (%d), not available\n",
			feature->info.name, err);
	}
}

/*
 * The firmware answered and reports support, but the matched model is known
 * to have a broken implementation. Keep the evidence for debugging, but do
 * not make the feature available.
 */
static void ls_deny_record(struct acer_wmi *acer,
			   const struct linuwu_sense_feature_desc *feature)
{
	linuwu_sense_feature_record_denied(acer, feature->info.bit);

	dev_warn(
		acer->parent,
		"feature %s: firmware reports support, denied by the model quirk\n",
		feature->info.name);
}

/*
 * A feature whose declared endpoints are missing cannot be probed. This is
 * different from a probe failure: the hardware may exist, but this boot has
 * no way to talk to it. Record it as deferred and disable only this feature.
 */
static void ls_probe_defer(struct acer_wmi *acer,
			   const struct linuwu_sense_feature_desc *feature,
			   unsigned long missing)
{
	linuwu_sense_feature_record_deferred(acer, feature->info.bit);

	dev_warn(
		acer->parent,
		"feature %s: required endpoint mask 0x%lx is missing, deferred\n",
		feature->info.name, missing);
}

static void ls_defer_missing_features(struct acer_wmi *acer)
{
	unsigned long required =
		ls_required_endpoints(
			~linuwu_sense_feature_disabled_mask(acer));
	unsigned long present =
		linuwu_sense_feature_endpoints_present(acer);
	unsigned long missing = required & ~present;
	unsigned int i;

	linuwu_sense_feature_set_endpoints_required(acer, required);
	if (!missing)
		return;

	dev_info(acer->parent,
		 "endpoints: required 0x%lx, present 0x%lx, missing 0x%lx\n",
		 required, present, missing);

	for (i = 0; i < ARRAY_SIZE(linuwu_sense_features); i++) {
		const struct linuwu_sense_feature_desc *feature =
			&linuwu_sense_features[i];
		unsigned long feature_missing;

		if (linuwu_sense_feature_is_disabled(acer, feature->info.bit))
			continue;

		feature_missing = feature->info.requires & missing;
		if (feature_missing)
			ls_probe_defer(acer, feature, feature_missing);
	}
}

static int ls_probe_fan_tach(struct acer_wmi *acer,
			     struct linuwu_sense_evidence *ev)
{
	u64 sensors;
	int err;

	err = linuwu_sense_gaming_get_supported_sensors(acer,
							     &sensors);
	if (err)
		return err;

	ev->sensors = sensors;
	if (!linuwu_sense_gaming_sensor_is_supported(
		    sensors, LINUWU_SENSE_GAMING_SENSOR_CPU_FAN_SPEED) &&
	    !linuwu_sense_gaming_sensor_is_supported(
		    sensors, LINUWU_SENSE_GAMING_SENSOR_GPU_FAN_SPEED))
		return -EOPNOTSUPP;

	return 0;
}

static int ls_probe_fan_control(struct acer_wmi *acer,
				struct linuwu_sense_evidence *ev)
{
	struct linuwu_sense_fan_probe probe;
	int err;

	err = linuwu_sense_fan_probe(acer, &probe);
	if (err)
		return err;

	ev->fan_read = probe.readable;
	ev->fan_pwm_read = probe.pwm_readable;
	return 0;
}

static int ls_probe_thermal_profile(struct acer_wmi *acer,
				    struct linuwu_sense_evidence *ev)
{
	unsigned long profiles = 0;
	int err;

	err = linuwu_sense_gaming_get_supported_thermal_profiles(
		acer, &profiles);
	if (err)
		return err;

	ev->profiles = profiles;

	if (!profiles)
		return -EOPNOTSUPP;

	return 0;
}

static int ls_probe_keyboard_4zone(struct acer_wmi *acer,
				   struct linuwu_sense_evidence *ev)
{
	return linuwu_sense_keyboard_probe(acer, ev);
}

static int ls_probe_battery_health(struct acer_wmi *acer,
				   struct linuwu_sense_evidence *ev)
{
	int enabled;
	int err;

	err = linuwu_sense_battery_get_mode(
		acer, LINUWU_SENSE_BATTERY_MODE_HEALTH, &enabled);

	if (!err && enabled != 0 && enabled != 1)
		err = -EOPNOTSUPP;
	if (!err)
		ev->battery_read |= LS_BATTERY_READ_HEALTH;

	return err;
}

static int ls_probe_battery_calibration(struct acer_wmi *acer,
					struct linuwu_sense_evidence *ev)
{
	int enabled;
	int err;

	err = linuwu_sense_battery_get_mode(
		acer, LINUWU_SENSE_BATTERY_MODE_CALIBRATION, &enabled);

	/* Calibration status may also represent an in-progress state. */
	if (!err)
		ev->battery_read |= LS_BATTERY_READ_CALIBRATION;

	return err;
}

static int ls_probe_usb_charging(struct acer_wmi *acer,
				 struct linuwu_sense_evidence *ev)
{
	int percent;
	int err;

	err = linuwu_sense_apge_get_usb_charging(acer, &percent);

	if (!err && percent != 0 && percent != 10 && percent != 20 &&
	    percent != 30)
		err = -EOPNOTSUPP;

	return err;
}

static int ls_probe_backlight_timeout(struct acer_wmi *acer,
				      struct linuwu_sense_evidence *ev)
{
	int state;
	int err;

	err = linuwu_sense_apge_get_backlight_timeout(acer, &state);

	if (!err && state != 0 && state != 1)
		err = -EOPNOTSUPP;

	return err;
}

static int ls_probe_boot_animation(struct acer_wmi *acer,
				   struct linuwu_sense_evidence *ev)
{
	int state;
	int err;

	err = linuwu_sense_gaming_get_boot_animation_sound(acer,
								 &state);

	if (!err && state != 0 && state != 1)
		err = -EOPNOTSUPP;

	return err;
}

static int ls_probe_lcd_override(struct acer_wmi *acer,
				 struct linuwu_sense_evidence *ev)
{
	int state;
	int err;

	err = linuwu_sense_gaming_get_lcd_override(acer, &state);

	if (!err && state != 0 && state != 1)
		err = -EOPNOTSUPP;

	return err;
}

/*
 * Verify every feature that is not explicitly disabled. The endpoint checks
 * and the quirk veto run first; only then is the firmware queried. A feature
 * whose verification does not produce a definite positive result stays
 * unavailable, even when it used to be on by default.
 */
void linuwu_sense_features_probe(struct acer_wmi *acer)
{
	struct linuwu_sense_evidence ev;
	unsigned int i;

	if (!acer)
		return;

	ls_defer_missing_features(acer);

	for (i = 0; i < ARRAY_SIZE(linuwu_sense_features); i++) {
		const struct linuwu_sense_feature_desc *feature =
			&linuwu_sense_features[i];
		int err;

		if (linuwu_sense_feature_is_disabled(acer, feature->info.bit))
			continue;

		/* Already recorded as deferred by the endpoint check. */
		if (feature->info.requires &
		    ~linuwu_sense_feature_endpoints_present(acer))
			continue;

		memset(&ev, 0, sizeof(ev));
		err = feature->verify(acer, &ev);
		if (!err)
			linuwu_sense_feature_set_evidence(
				acer, feature->info.bit, &ev);

		if (!err &&
		    (linuwu_sense_feature_denied_mask(acer) &
		     feature->info.bit))
			ls_deny_record(acer, feature);
		else
			ls_verify_record(acer, feature, err);
	}

	linuwu_sense_feature_update_effective(acer);
	linuwu_sense_fan_configure(
		acer,
		linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_CONTROL) ?
			linuwu_sense_feature_fan_read_mask(acer) :
			0);
}
