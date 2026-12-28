// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Module-parameter parsing and immutable configuration for Linuwu-Sense.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/kernel.h>
#include <linux/kstrtox.h>
#include <linux/module.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#include "linuwu_sense_config.h"
#include "linuwu_sense_feature.h"

struct linuwu_sense_config {
	u32 disabled;
	struct linuwu_sense_keyboard_options keyboard;
};

static bool ec_raw_mode;
module_param(ec_raw_mode, bool, 0444);
MODULE_PARM_DESC(ec_raw_mode, "Enable EC raw mode");

static bool linuwu_sense_test_mode;
module_param_named(test_mode, linuwu_sense_test_mode, bool, 0644);
MODULE_PARM_DESC(test_mode, "Enable verbose driver logging (default: 0)");

static char feature_param[512];
static char options_param[512];
static struct linuwu_sense_config linuwu_sense_config;

static int ls_param_store(char *dst, size_t size, const char *val,
			  const char *name)
{
	size_t len;

	if (!val) {
		pr_warn("%s= without a value, using defaults\n", name);
		dst[0] = '\0';
		return 0;
	}

	len = strlen(val);
	if (len >= size) {
		pr_warn("%s= value truncated to %zu bytes\n", name, size - 1);
		len = size - 1;
	}

	memcpy(dst, val, len);
	dst[len] = '\0';

	return 0;
}

static int feature_param_set(const char *val, const struct kernel_param *kp)
{
	return ls_param_store(feature_param, sizeof(feature_param), val,
			      "feature");
}

static int feature_param_get(char *buffer, const struct kernel_param *kp)
{
	return sysfs_emit(buffer, "%s\n", feature_param);
}

static const struct kernel_param_ops feature_param_ops = {
	.flags = KERNEL_PARAM_OPS_FL_NOARG,
	.set = feature_param_set,
	.get = feature_param_get,
};

module_param_cb(feature, &feature_param_ops, NULL, 0444);
MODULE_PARM_DESC(feature, "Feature opt-out: <feature>.enable=0,...");

static int options_param_set(const char *val, const struct kernel_param *kp)
{
	return ls_param_store(options_param, sizeof(options_param), val,
			      "options");
}

static int options_param_get(char *buffer, const struct kernel_param *kp)
{
	return sysfs_emit(buffer, "%s\n", options_param);
}

static const struct kernel_param_ops options_param_ops = {
	.flags = KERNEL_PARAM_OPS_FL_NOARG,
	.set = options_param_set,
	.get = options_param_get,
};

module_param_cb(options, &options_param_ops, NULL, 0444);
MODULE_PARM_DESC(options, "Feature options: <feature>.<option>=<value>,...");

static int ls_parse_rgb(const char *value, u32 *rgb)
{
	u32 val;

	if (kstrtou32(value, 16, &val) || val > 0xffffff)
		return -EINVAL;

	*rgb = val;
	return 0;
}

/*
 * feature= is an opt-out: <feature>.enable=0 excludes a feature from
 * verification and publication, while .enable=1 (or no token at all) leaves
 * the decision to hardware evidence.
 */
static void ls_parse_feature_param(void)
{
	char buf[sizeof(feature_param)];
	char *token, *next, *eq, *dot;
	u32 feature;
	u8 enable;

	strscpy(buf, feature_param, sizeof(buf));
	next = buf;

	for (token = strsep(&next, ","); token;
	     token = strsep(&next, ",")) {
		token = strim(token);
		if (!*token)
			continue;

		eq = strchr(token, '=');
		if (!eq) {
			pr_warn("feature: '%s' has no value, ignored\n", token);
			continue;
		}
		*eq++ = '\0';
		token = strim(token);
		eq = strim(eq);

		dot = strrchr(token, '.');
		if (!dot || strcmp(dot, ".enable")) {
			pr_warn("feature: '%s' ignored, only <feature>.enable is accepted\n",
				token);
			continue;
		}
		*dot = '\0';

		if (linuwu_sense_feature_lookup(token, &feature)) {
			pr_warn("feature: unknown feature '%s', ignored\n",
				token);
			continue;
		}

		if (kstrtou8(eq, 10, &enable) || enable > 1) {
			pr_warn("feature: invalid enable value for '%s', ignored\n",
				token);
			continue;
		}

		if (enable)
			linuwu_sense_config.disabled &= ~feature;
		else
			linuwu_sense_config.disabled |= feature;
	}
}

static void ls_parse_options_param(void)
{
	char buf[sizeof(options_param)];
	char *token, *next, *eq, *dot;
	u32 feature, rgb;
	int zone;

	strscpy(buf, options_param, sizeof(buf));
	next = buf;

	for (token = strsep(&next, ","); token;
	     token = strsep(&next, ",")) {
		token = strim(token);
		if (!*token)
			continue;

		eq = strchr(token, '=');
		if (!eq) {
			pr_warn("options: '%s' has no value, ignored\n", token);
			continue;
		}
		*eq++ = '\0';
		token = strim(token);
		eq = strim(eq);

		dot = strrchr(token, '.');
		if (!dot) {
			pr_warn("options: '%s' is not <feature>.<option>, ignored\n",
				token);
			continue;
		}
		*dot++ = '\0';

		if (linuwu_sense_feature_lookup(token, &feature)) {
			pr_warn("options: unknown feature '%s', ignored\n", token);
			continue;
		}

		if (!strcmp(dot, "enable")) {
			pr_warn("options: '%s.enable' belongs in feature=, ignored\n",
				token);
			continue;
		}

		if (linuwu_sense_config.disabled & feature) {
			pr_warn("options: '%s.%s' ignored, feature is disabled\n",
				token, dot);
			continue;
		}

		if (feature == LS_FEAT_KEYBOARD_4ZONE) {
			if (!strcmp(dot, "firstzone"))
				zone = 0;
			else if (!strcmp(dot, "secondzone"))
				zone = 1;
			else if (!strcmp(dot, "thirdzone"))
				zone = 2;
			else if (!strcmp(dot, "fourthzone"))
				zone = 3;
			else {
				pr_warn("options: unknown keyboard_4zone option '%s', ignored\n",
					dot);
				continue;
			}

			if (ls_parse_rgb(eq, &rgb)) {
				pr_warn("options: invalid colour for keyboard_4zone.%s, ignored\n",
					dot);
				continue;
			}

			linuwu_sense_config.keyboard.valid[zone] = true;
			linuwu_sense_config.keyboard.rgb[zone] = rgb;
			continue;
		}

		pr_warn("options: unknown option '%s' for feature '%s', ignored\n",
			dot, token);
	}
}

int linuwu_sense_config_init(void)
{
	memset(&linuwu_sense_config, 0, sizeof(linuwu_sense_config));
	ls_parse_feature_param();
	ls_parse_options_param();

	return 0;
}

bool linuwu_sense_config_ec_raw_mode(void)
{
	return ec_raw_mode;
}

u32 linuwu_sense_config_disabled_features(void)
{
	return linuwu_sense_config.disabled;
}

const struct linuwu_sense_keyboard_options *
linuwu_sense_config_keyboard_options(void)
{
	return &linuwu_sense_config.keyboard;
}

bool linuwu_sense_config_test_mode(void)
{
	return READ_ONCE(linuwu_sense_test_mode);
}
