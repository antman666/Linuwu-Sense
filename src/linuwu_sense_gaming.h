/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef _LINUWU_SENSE_GAMING_H_
#define _LINUWU_SENSE_GAMING_H_

#include <linux/types.h>

#include "linuwu_sense_profile.h"

struct acer_wmi;

enum linuwu_sense_gaming_sensor {
	LINUWU_SENSE_GAMING_SENSOR_CPU_TEMPERATURE = 0x01,
	LINUWU_SENSE_GAMING_SENSOR_CPU_FAN_SPEED = 0x02,
	LINUWU_SENSE_GAMING_SENSOR_EXTERNAL_TEMPERATURE_2 = 0x03,
	LINUWU_SENSE_GAMING_SENSOR_GPU_FAN_SPEED = 0x06,
	LINUWU_SENSE_GAMING_SENSOR_GPU_TEMPERATURE = 0x0A,
};

/* Public calls serialize WMI access and resolve the Gaming endpoint. */
int linuwu_sense_gaming_get_power_source(struct acer_wmi *acer, bool *on_ac);
int linuwu_sense_gaming_get_supported_thermal_profiles(
	struct acer_wmi *acer, unsigned long *choices);
int linuwu_sense_gaming_get_thermal_profile(
	struct acer_wmi *acer, enum linuwu_sense_thermal_profile *profile);
int linuwu_sense_gaming_set_thermal_profile(
	struct acer_wmi *acer, enum linuwu_sense_thermal_profile profile);
int linuwu_sense_gaming_get_lcd_override(struct acer_wmi *acer, int *state);
int linuwu_sense_gaming_set_lcd_override(struct acer_wmi *acer, bool enable);
int linuwu_sense_gaming_get_boot_animation_sound(struct acer_wmi *acer,
						 int *state);
int linuwu_sense_gaming_set_boot_animation_sound(struct acer_wmi *acer,
						 bool enable);
int linuwu_sense_gaming_get_supported_sensors(struct acer_wmi *acer,
					      u64 *sensors);
int linuwu_sense_gaming_read_sensor(struct acer_wmi *acer,
				    enum linuwu_sense_gaming_sensor sensor,
				    long *value);

/* Internal transaction variants; the caller must hold acer->lock. */
int linuwu_sense_gaming_get_power_source_locked(struct acer_wmi *acer,
						bool *on_ac);
int linuwu_sense_gaming_get_supported_thermal_profiles_locked(
	struct acer_wmi *acer, unsigned long *choices);
int linuwu_sense_gaming_get_thermal_profile_locked(
	struct acer_wmi *acer, enum linuwu_sense_thermal_profile *profile);
int linuwu_sense_gaming_set_thermal_profile_locked(
	struct acer_wmi *acer, enum linuwu_sense_thermal_profile profile);
int linuwu_sense_gaming_read_sensor_locked(
	struct acer_wmi *acer, enum linuwu_sense_gaming_sensor sensor,
	long *value);

bool linuwu_sense_gaming_sensor_is_supported(
	u64 sensors, enum linuwu_sense_gaming_sensor sensor);

#endif /* _LINUWU_SENSE_GAMING_H_ */
