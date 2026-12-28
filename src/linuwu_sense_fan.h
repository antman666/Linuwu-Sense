/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef _LINUWU_SENSE_FAN_H_
#define _LINUWU_SENSE_FAN_H_

#include <linux/types.h>

struct acer_wmi;

enum linuwu_sense_fan {
	LINUWU_SENSE_FAN_CPU,
	LINUWU_SENSE_FAN_GPU,
};

enum linuwu_sense_fan_mode {
	LINUWU_SENSE_FAN_MODE_AUTO = 1,
	LINUWU_SENSE_FAN_MODE_TURBO = 2,
	LINUWU_SENSE_FAN_MODE_CUSTOM = 3,
};

struct linuwu_sense_fan_probe {
	u8 readable;
	u8 pwm_readable;
};

int linuwu_sense_fan_init(struct acer_wmi *acer);
void linuwu_sense_fan_exit(struct acer_wmi *acer);

/* Called by feature verification before the fan channels are published. */
int linuwu_sense_fan_probe(struct acer_wmi *acer,
			   struct linuwu_sense_fan_probe *probe);
void linuwu_sense_fan_configure(struct acer_wmi *acer, u8 channels);

/*
 * Capability queries are lockless; state-changing and WMI APIs lock
 * internally.
 */
bool linuwu_sense_fan_control_supported(const struct acer_wmi *acer);
bool linuwu_sense_fan_channel_supported(const struct acer_wmi *acer,
					enum linuwu_sense_fan fan);
bool linuwu_sense_fan_rpm_supported(const struct acer_wmi *acer,
				   enum linuwu_sense_fan fan);
int linuwu_sense_fan_get_rpm(struct acer_wmi *acer,
			     enum linuwu_sense_fan fan, long *rpm);
int linuwu_sense_fan_get_mode(struct acer_wmi *acer,
			      enum linuwu_sense_fan fan,
			      enum linuwu_sense_fan_mode *mode);
int linuwu_sense_fan_set_mode(struct acer_wmi *acer,
			      enum linuwu_sense_fan fan,
			      enum linuwu_sense_fan_mode mode);
int linuwu_sense_fan_get_pwm(struct acer_wmi *acer,
			     enum linuwu_sense_fan fan, u8 *percentage);
int linuwu_sense_fan_set_pwm(struct acer_wmi *acer,
			     enum linuwu_sense_fan fan, int percentage);
int linuwu_sense_fan_get_turbo(struct acer_wmi *acer, bool *enabled);
int linuwu_sense_fan_set_turbo(struct acer_wmi *acer, bool enabled);

/* Lifecycle methods lock internally; endpoint removal preserves caller lock. */
int linuwu_sense_fan_start(struct acer_wmi *acer);
int linuwu_sense_fan_shutdown(struct acer_wmi *acer);
int linuwu_sense_fan_endpoint_remove_locked(struct acer_wmi *acer);
u8 linuwu_sense_fan_mode_uncertain_locked(struct acer_wmi *acer);

#endif /* _LINUWU_SENSE_FAN_H_ */
