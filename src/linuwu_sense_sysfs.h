// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef _LINUWU_SENSE_SYSFS_H_
#define _LINUWU_SENSE_SYSFS_H_

struct acer_wmi;

/* Publish the vendor sysfs group selected by the matched interface family. */
void linuwu_sense_sysfs_init(struct acer_wmi *acer);

#endif /* _LINUWU_SENSE_SYSFS_H_ */
