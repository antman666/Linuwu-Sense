// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Acer APGE WMI backend for the Predator/Nitro driver.
 *
 * WMID_GUID3 owns the shared system-function protocol used by EC/Launch
 * Manager setup, USB charging, RF button setup and keyboard backlight timeout.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/lockdep.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/unaligned.h>
#include <linux/wmi.h>

#include "linuwu_sense.h"
#include "linuwu_sense_apge.h"

#define LINUWU_SENSE_APGE_SET_FUNCTION 1
#define LINUWU_SENSE_APGE_GET_FUNCTION 2

struct linuwu_sense_apge_app_status {
	u8 function_num;
	u16 commun_devices;
	u16 devices;
	u8 app_status;
	u8 app_mask;
	u8 reserved;
} __packed;

struct linuwu_sense_apge_function_result {
	u8 error_code;
	u8 ec_return_value;
	u16 reserved;
} __packed;

static int ls_apge_decode_result(const struct wmi_buffer *output, u64 *result)
{
	if (!output->data)
		return -EIO;

	if (output->length >= sizeof(*result))
		*result = get_unaligned_le64(output->data);
	else if (output->length >= sizeof(u32))
		*result = get_unaligned_le32(output->data);
	else
		return -EIO;

	return 0;
}

static int ls_apge_set_app_status_locked(
	struct acer_wmi *acer,
	const struct linuwu_sense_apge_app_status *status,
	struct linuwu_sense_apge_function_result *result)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_APGE);
	struct wmi_buffer input = {
		.length = sizeof(*status),
		.data = (void *)status,
	};
	struct wmi_buffer output = {};
	int err;

	lockdep_assert_held(&acer->lock);
	if (!wdev)
		return -ENODEV;

	err = wmidev_invoke_method(wdev, 0, LINUWU_SENSE_APGE_SET_FUNCTION,
				   &input, &output, sizeof(*result));
	if (err)
		goto out;

	if (!output.data || output.length < sizeof(*result)) {
		err = -EIO;
		goto out;
	}

	memcpy(result, output.data, sizeof(*result));
out:
	kfree(output.data);
	return err;
}

static int ls_apge_get_function_locked(struct acer_wmi *acer, u64 function,
				       u64 *value)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_APGE);
	struct wmi_buffer input = {
		.length = sizeof(function),
		.data = &function,
	};
	struct wmi_buffer output = {};
	int err;

	lockdep_assert_held(&acer->lock);
	if (!wdev)
		return -ENODEV;

	err = wmidev_invoke_method(wdev, 0, LINUWU_SENSE_APGE_GET_FUNCTION,
				   &input, &output, sizeof(u32));
	if (!err)
		err = ls_apge_decode_result(&output, value);

	kfree(output.data);
	return err;
}

static int ls_apge_set_function_locked(struct acer_wmi *acer, u64 function,
				       u64 *status)
{
	struct wmi_device *wdev =
		linuwu_sense_endpoint_get_locked(acer, ACER_WMI_GUID_WMID_APGE);
	struct wmi_buffer input = {
		.length = sizeof(function),
		.data = &function,
	};
	struct wmi_buffer output = {};
	int err;

	lockdep_assert_held(&acer->lock);
	if (!wdev)
		return -ENODEV;

	err = wmidev_invoke_method(wdev, 0, LINUWU_SENSE_APGE_SET_FUNCTION,
				   &input, &output, sizeof(u32));
	if (!err)
		err = ls_apge_decode_result(&output, status);

	kfree(output.data);
	return err;
}

bool linuwu_sense_apge_is_available(struct acer_wmi *acer)
{
	bool available;

	if (!acer)
		return false;

	mutex_lock(&acer->lock);
	available = !!linuwu_sense_endpoint_get_locked(acer,
						ACER_WMI_GUID_WMID_APGE);
	mutex_unlock(&acer->lock);

	return available;
}

static int ls_apge_set_app_status(
	struct acer_wmi *acer, u8 app_status, u8 app_mask,
	struct linuwu_sense_apge_function_result *result)
{
	struct linuwu_sense_apge_app_status input = {
		.function_num = 0x1,
		.commun_devices = 0xFFFF,
		.devices = 0xFFFF,
		.app_status = app_status,
		.app_mask = app_mask,
	};
	int err;

	if (!acer || !result)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = ls_apge_set_app_status_locked(acer, &input, result);
	mutex_unlock(&acer->lock);

	return err;
}

static int ls_apge_enable_application(struct acer_wmi *acer, u8 app_status,
				      u8 app_mask, const char *name)
{
	struct linuwu_sense_apge_function_result result;
	int err;

	err = ls_apge_set_app_status(acer, app_status, app_mask, &result);
	if (err)
		return err;

	if (result.error_code || result.ec_return_value)
		pr_warn("Enabling %s failed: 0x%x - 0x%x\n", name,
			result.error_code, result.ec_return_value);
	else
		linuwu_sense_pr_dbg("Enabled %s\n", name);

	return 0;
}

int linuwu_sense_apge_enable_ec_raw(struct acer_wmi *acer)
{
	/* Launch Manager deactivated. */
	return ls_apge_enable_application(acer, 0x00, 0x01, "EC raw mode");
}

int linuwu_sense_apge_enable_launch_manager(struct acer_wmi *acer)
{
	/* Launch Manager active. */
	return ls_apge_enable_application(acer, 0x01, 0x01,
					  "Launch Manager");
}

int linuwu_sense_apge_enable_rf_button(struct acer_wmi *acer)
{
	/* RF Button active. */
	return ls_apge_enable_application(acer, 0x10, 0x10, "RF Button");
}

int linuwu_sense_apge_get_usb_charging(struct acer_wmi *acer, int *percent)
{
	u64 result;
	int err;

	if (!acer || !percent)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = ls_apge_get_function_locked(acer, 0x4, &result);
	mutex_unlock(&acer->lock);
	if (err) {
		linuwu_sense_pr_dbg("Error getting usb charging status: %d\n", err);
		return err;
	}

	linuwu_sense_pr_dbg("usb charging get status: %llu\n", result);
	/* -1 means unknown value. */
	*percent = result == 663296  ? 0 :
		   result == 659200  ? 10 :
		   result == 1314560 ? 20 :
		   result == 1969920 ? 30 : -1;

	return 0;
}

int linuwu_sense_apge_set_usb_charging(struct acer_wmi *acer, u8 percent)
{
	u64 input_value;
	u64 result;
	int err;

	if (!acer)
		return -EINVAL;

	linuwu_sense_pr_dbg("usb charging set value: %u\n", percent);
	/* Unknown values retain the historical behaviour: charging off. */
	input_value = percent == 0  ? 663300 :
		      percent == 10 ? 659204 :
		      percent == 20 ? 1314564 :
		      percent == 30 ? 1969924 : 663300;

	mutex_lock(&acer->lock);
	err = ls_apge_set_function_locked(acer, input_value, &result);
	mutex_unlock(&acer->lock);
	if (err) {
		pr_err("Error setting usb charging status: %d\n", err);
		return err;
	}

	linuwu_sense_pr_dbg("usb charging set status: %llu\n", result);
	return result ? -EIO : 0;
}

int linuwu_sense_apge_get_backlight_timeout(struct acer_wmi *acer, int *state)
{
	u64 result;
	int err;

	if (!acer || !state)
		return -EINVAL;

	mutex_lock(&acer->lock);
	err = ls_apge_get_function_locked(acer, 0x88401, &result);
	mutex_unlock(&acer->lock);
	if (err) {
		linuwu_sense_pr_dbg("Error getting backlight_timeout status: %d\n",
				    err);
		return err;
	}

	linuwu_sense_pr_dbg("backlight_timeout get status: %llu\n", result);
	*state = result == 0x1E0000080000 ? 1 : result == 0x80000 ? 0 : -1;
	return 0;
}

int linuwu_sense_apge_set_backlight_timeout(struct acer_wmi *acer,
					    bool enable)
{
	u64 result;
	int err;

	if (!acer)
		return -EINVAL;

	linuwu_sense_pr_dbg("backlight_timeout set value: %d\n", enable);
	mutex_lock(&acer->lock);
	err = ls_apge_set_function_locked(
		acer, enable ? 0x1E0000088402 : 0x88402, &result);
	mutex_unlock(&acer->lock);
	if (err) {
		pr_err("Error setting backlight_timeout status: %d\n", err);
		return err;
	}

	linuwu_sense_pr_dbg("backlight_timeout set status: %llu\n", result);
	return result ? -EIO : 0;
}
