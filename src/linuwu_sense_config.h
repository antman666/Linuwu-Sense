/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef _LINUWU_SENSE_CONFIG_H_
#define _LINUWU_SENSE_CONFIG_H_

#include <linux/types.h>

struct linuwu_sense_keyboard_options {
	bool valid[4];
	u32 rgb[4];
};

int linuwu_sense_config_init(void);
bool linuwu_sense_config_ec_raw_mode(void);
bool linuwu_sense_config_test_mode(void);
u32 linuwu_sense_config_disabled_features(void);
const struct linuwu_sense_keyboard_options *
linuwu_sense_config_keyboard_options(void);

#endif /* _LINUWU_SENSE_CONFIG_H_ */
