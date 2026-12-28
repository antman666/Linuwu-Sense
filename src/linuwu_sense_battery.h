/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 *  Battery WMI commands for the Acer Predator/Nitro driver.
 */
#ifndef _LINUWU_SENSE_BATTERY_H_
#define _LINUWU_SENSE_BATTERY_H_

#include <linux/types.h>

struct acer_wmi;

/*
 * Battery health control functions of the WMID battery device.
 */
enum linuwu_sense_battery_mode {
	LINUWU_SENSE_BATTERY_MODE_HEALTH = 1,
	LINUWU_SENSE_BATTERY_MODE_CALIBRATION = 2,
};

/* Public operations resolve the Battery endpoint and serialize WMI. */
int linuwu_sense_battery_get_mode(struct acer_wmi *acer,
				  enum linuwu_sense_battery_mode mode,
				  int *enabled);
int linuwu_sense_battery_set_mode(struct acer_wmi *acer,
				  enum linuwu_sense_battery_mode mode,
				  u8 status);

#endif /* _LINUWU_SENSE_BATTERY_H_ */
