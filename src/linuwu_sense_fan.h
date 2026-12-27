/* SPDX-License-Identifier: GPL-2.0 */
#ifndef LINUWU_SENSE_FAN_H
#define LINUWU_SENSE_FAN_H

#include <linux/types.h>

struct acer_wmi;
struct wmi_device;

/* Runtime state owned by the Acer fan-control feature. */
struct linuwu_sense_fan_state {
	bool cpu_control;
	bool gpu_control;
	bool control_stopped;
	u8 mode_uncertain;
};

enum linuwu_sense_fan {
	LINUWU_SENSE_FAN_CPU,
	LINUWU_SENSE_FAN_GPU,
};

enum linuwu_sense_fan_mode {
	LINUWU_SENSE_FAN_MODE_AUTO = 1,
	LINUWU_SENSE_FAN_MODE_TURBO = 2,
	LINUWU_SENSE_FAN_MODE_CUSTOM = 3,
};

/*
 * Locking: the caller holds acer->lock while it resolves the WMI device and
 * issues the command, so the endpoint cannot be removed in between. These
 * functions neither take nor release any driver lock themselves.
 */
int linuwu_sense_fan_set_mode(struct wmi_device *wdev, bool cpu_fan,
			      bool gpu_fan,
			      enum linuwu_sense_fan_mode fan_mode);

int linuwu_sense_fan_get_mode(struct wmi_device *wdev,
			      enum linuwu_sense_fan fan,
			      enum linuwu_sense_fan_mode *fan_mode);

int linuwu_sense_fan_set_speed(struct wmi_device *wdev,
			       enum linuwu_sense_fan fan, int percentage);

/*
 * Read the manual duty cycle stored by the firmware. This is not a live PWM
 * reading: automatic and turbo mode keep returning the last manual value, so
 * the caller must only use it in manual mode.
 */
int linuwu_sense_fan_get_speed(struct wmi_device *wdev,
			       enum linuwu_sense_fan fan, u8 *percentage);

/*
 * Policy and transaction helpers. The caller holds acer->lock throughout.
 * They resolve the WMI endpoint through the core and retain the per-channel
 * uncertainty state in struct linuwu_sense_fan_state.
 */
bool linuwu_sense_fan_control_supported(const struct acer_wmi *acer);
int linuwu_sense_fan_set_mode_verified_locked(
	struct acer_wmi *acer, struct wmi_device *wdev,
	enum linuwu_sense_fan fan, enum linuwu_sense_fan_mode mode,
	bool *set_verified);
int linuwu_sense_fan_set_turbo_mode_locked(struct acer_wmi *acer, bool turbo,
					   u8 *written);
int linuwu_sense_fan_restore_mode_locked(struct acer_wmi *acer);

#endif /* LINUWU_SENSE_FAN_H */
