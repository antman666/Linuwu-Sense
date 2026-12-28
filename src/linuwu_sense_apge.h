/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef _LINUWU_SENSE_APGE_H_
#define _LINUWU_SENSE_APGE_H_

#include <linux/types.h>

struct acer_wmi;

bool linuwu_sense_apge_is_available(struct acer_wmi *acer);
int linuwu_sense_apge_enable_ec_raw(struct acer_wmi *acer);
int linuwu_sense_apge_enable_launch_manager(struct acer_wmi *acer);
int linuwu_sense_apge_enable_rf_button(struct acer_wmi *acer);
int linuwu_sense_apge_get_usb_charging(struct acer_wmi *acer, int *percent);
int linuwu_sense_apge_set_usb_charging(struct acer_wmi *acer, u8 percent);
int linuwu_sense_apge_get_backlight_timeout(struct acer_wmi *acer,
					    int *state);
int linuwu_sense_apge_set_backlight_timeout(struct acer_wmi *acer,
					    bool enable);

#endif /* _LINUWU_SENSE_APGE_H_ */
