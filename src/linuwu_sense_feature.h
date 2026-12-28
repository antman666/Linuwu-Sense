/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef _LINUWU_SENSE_FEATURE_H_
#define _LINUWU_SENSE_FEATURE_H_

#include <linux/bits.h>
#include <linux/types.h>

struct acer_wmi;

struct linuwu_sense_feature_info {
	const char *name;
	u32 bit;
	unsigned long requires;
};

unsigned int linuwu_sense_feature_count(void);
const struct linuwu_sense_feature_info *
linuwu_sense_feature_get_info(unsigned int index);
int linuwu_sense_feature_lookup(const char *name, u32 *feature);
int linuwu_sense_feature_index(u32 feature);
void linuwu_sense_features_probe(struct acer_wmi *acer);

/* Independently verified hardware features. */
#define LS_FEAT_FAN_TACH BIT(0)
#define LS_FEAT_FAN_CONTROL BIT(1)
#define LS_FEAT_THERMAL_PROFILE BIT(2)
#define LS_FEAT_KEYBOARD_4ZONE BIT(3)
#define LS_FEAT_BATTERY_HEALTH BIT(4)
#define LS_FEAT_USB_CHARGING BIT(5)
#define LS_FEAT_BACKLIGHT_TIMEOUT BIT(6)
#define LS_FEAT_BOOT_ANIMATION BIT(7)
#define LS_FEAT_LCD_OVERRIDE BIT(8)
#define LS_FEAT_BATTERY_CALIBRATION BIT(9)
#define LS_FEAT_COUNT 10

#define LS_BATTERY_READ_HEALTH BIT(0)
#define LS_BATTERY_READ_CALIBRATION BIT(1)

enum linuwu_sense_probe_state {
	LS_PROBE_NOT_PROBED,
	LS_PROBE_SUPPORTED,
	LS_PROBE_UNSUPPORTED,
	LS_PROBE_INCONCLUSIVE,
	LS_PROBE_DEFERRED,
};

/* Probe output and immutable hardware evidence collected during setup. */
struct linuwu_sense_evidence {
	u64 sensors;
	unsigned long profiles;
	u8 fan_read;
	u8 fan_write;
	u8 fan_pwm_read;
	u8 fan_pwm_write_readback;
	u8 keyboard_backlight_read;
	u8 keyboard_zone_read;
	u8 battery_read;
};

/* Read-only diagnostic snapshot. Callers must hold acer->lock. */
struct linuwu_sense_feature_snapshot {
	u32 denied;
	u32 disabled;
	u32 available;
	u32 effective;
	u32 read_ok;
	u32 write_ok;
	u8 state[LS_FEAT_COUNT];
	s16 last_err[LS_FEAT_COUNT];
	s16 publish_err[LS_FEAT_COUNT];
	struct linuwu_sense_evidence evidence;
	unsigned long endpoints_present;
	unsigned long endpoints_required;
};

int linuwu_sense_features_init(struct acer_wmi *acer, u32 disabled,
			       u32 denied);
void linuwu_sense_features_exit(struct acer_wmi *acer);

void linuwu_sense_feature_set_endpoints(struct acer_wmi *acer,
					unsigned long present,
					unsigned long required);
unsigned long linuwu_sense_feature_endpoints_present(
	const struct acer_wmi *acer);
unsigned long linuwu_sense_feature_endpoints_required(
	const struct acer_wmi *acer);

bool linuwu_sense_feature_is_disabled(const struct acer_wmi *acer,
				      u32 feature);
bool linuwu_sense_feature_is_effective(const struct acer_wmi *acer,
				       u32 feature);
u32 linuwu_sense_feature_effective_mask(const struct acer_wmi *acer);
u32 linuwu_sense_feature_available_mask(const struct acer_wmi *acer);
u32 linuwu_sense_feature_disabled_mask(const struct acer_wmi *acer);
u32 linuwu_sense_feature_denied_mask(const struct acer_wmi *acer);

/* Returns zero unless LS_FEAT_FAN_TACH is effective. */
u64 linuwu_sense_feature_sensor_mask(const struct acer_wmi *acer);
u8 linuwu_sense_feature_fan_read_mask(const struct acer_wmi *acer);
u8 linuwu_sense_feature_fan_pwm_read_mask(const struct acer_wmi *acer);
bool linuwu_sense_feature_keyboard_backlight_readable(
	const struct acer_wmi *acer);
u8 linuwu_sense_feature_keyboard_zone_read_mask(
	const struct acer_wmi *acer);

/*
 * Queries are lockless and return snapshots of manager-owned state. Mutators
 * acquire acer->lock internally, except functions explicitly suffixed with
 * _locked, which require the caller to hold it.
 */
void linuwu_sense_feature_publish_failed(struct acer_wmi *acer,
					 u32 feature, int err);
void linuwu_sense_feature_note_write(struct acer_wmi *acer,
					 u32 feature);
void linuwu_sense_feature_note_write_locked(struct acer_wmi *acer,
					    u32 feature);
void linuwu_sense_feature_note_fan_write_locked(struct acer_wmi *acer,
						u8 channels);
void linuwu_sense_feature_note_fan_pwm_readback_locked(
	struct acer_wmi *acer, u8 channels, u8 matched);
void linuwu_sense_feature_snapshot_locked(
	struct acer_wmi *acer,
	struct linuwu_sense_feature_snapshot *snapshot);

#endif /* _LINUWU_SENSE_FEATURE_H_ */
