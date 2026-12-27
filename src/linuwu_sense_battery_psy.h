/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef _LINUWU_SENSE_BATTERY_PSY_H_
#define _LINUWU_SENSE_BATTERY_PSY_H_

struct acer_wmi;

/* Register the Acer charge-threshold extension on the existing ACPI battery. */
int linuwu_sense_battery_psy_init(struct acer_wmi *acer);

#endif /* _LINUWU_SENSE_BATTERY_PSY_H_ */
