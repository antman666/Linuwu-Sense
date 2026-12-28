/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUWU_SENSE_HWMON_H_
#define _LINUWU_SENSE_HWMON_H_

#include <linux/types.h>

struct acer_wmi;
struct device;

/*
 * Register the hwmon frontend of an instance. Exposes the firmware sensor
 * readings and the fan control channels; nothing is registered when the
 * machine provides neither of them.
 */
int linuwu_sense_hwmon_init(struct acer_wmi *acer, struct device *dev);

#endif /* _LINUWU_SENSE_HWMON_H_ */
