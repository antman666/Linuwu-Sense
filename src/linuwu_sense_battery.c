// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *  Battery WMI commands for the Acer Predator/Nitro driver.
 *
 *  This module implements the health and calibration methods of the WMID
 *  battery device. The firmware remains the owner of the battery state.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/kernel.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/wmi.h>

#include "linuwu_sense.h"
#include "linuwu_sense_battery.h"

/*
 * Method IDs of the WMID battery device
 */
#define ACER_WMID_GET_BATTERY_HEALTH_CONTROL_STATUS_METHODID 20
#define ACER_WMID_SET_BATTERY_HEALTH_CONTROL_METHODID 21

struct get_battery_health_control_status_input {
	u8 uBatteryNo;
	u8 uFunctionQuery;
	u8 uReserved[2];
} __packed;

struct get_battery_health_control_status_output {
	u8 uFunctionList;
	u8 uReturn[2];
	u8 uFunctionStatus[5];
} __packed;

struct set_battery_health_control_input {
	u8 uBatteryNo;
	u8 uFunctionMask;
	u8 uFunctionStatus;
	u8 uReservedIn[5];
} __packed;

/*
 * SetBatteryHealthControl returns two uint16 values. Only uReturn carries the
 * method status, uReservedOut is reserved and has no documented meaning.
 */
struct set_battery_health_control_output {
	__le16 uReturn;
	__le16 uReservedOut;
} __packed;

static int ls_battery_get_mode(struct wmi_device *wdev,
			       enum linuwu_sense_battery_mode mode,
			       int *enabled)
{
	struct get_battery_health_control_status_input params = {
		.uBatteryNo = 0x1,
		.uFunctionQuery = 0x1,
		.uReserved = { 0x0, 0x0 }
	};
	struct get_battery_health_control_status_output ret;
	struct wmi_buffer input = {
		.length = sizeof(params),
		.data = &params,
	};
	struct wmi_buffer output = {};
	int err;

	linuwu_sense_pr_dbg("battery health query: %d\n", mode);

	if (!wdev)
		return -ENODEV;
	if (!enabled)
		return -EINVAL;

	err = wmidev_invoke_method(
		wdev, 0, ACER_WMID_GET_BATTERY_HEALTH_CONTROL_STATUS_METHODID,
		&input, &output, sizeof(ret));
	if (err) {
		linuwu_sense_pr_dbg(
			"Unexpected output getting battery health status: %d\n",
			err);
		goto out;
	}

	if (!output.data || output.length < sizeof(ret)) {
		err = -EIO;
		goto out;
	}
	memcpy(&ret, output.data, sizeof(ret));

	/* Method 20's two-byte uReturn status must be zero on success. */
	if (ret.uReturn[0] || ret.uReturn[1]) {
		err = -EIO;
		goto out;
	}

	/* uFunctionList is a bitmask using the SET function-mask values. */
	if (mode != LINUWU_SENSE_BATTERY_MODE_HEALTH &&
	    mode != LINUWU_SENSE_BATTERY_MODE_CALIBRATION) {
		err = -EINVAL;
		goto out;
	}
	if (!(ret.uFunctionList & (u8)mode)) {
		err = -EOPNOTSUPP;
		goto out;
	}

	switch (mode) {
	case LINUWU_SENSE_BATTERY_MODE_HEALTH:
		*enabled = ret.uFunctionStatus[0];
		break;
	case LINUWU_SENSE_BATTERY_MODE_CALIBRATION:
		*enabled = ret.uFunctionStatus[1];
		break;
	default:
		err = -EINVAL;
		break;
	}

out:
	kfree(output.data);
	return err;
}

static int ls_battery_set_mode(struct wmi_device *wdev,
			       enum linuwu_sense_battery_mode mode, u8 status)
{
	struct set_battery_health_control_input params = {
		.uBatteryNo = 0x1,
		.uFunctionMask = mode,
		.uFunctionStatus = status,
		.uReservedIn = { 0x0, 0x0, 0x0, 0x0, 0x0 }
	};
	struct set_battery_health_control_output ret;
	struct wmi_buffer input = {
		.length = sizeof(params),
		.data = &params,
	};
	struct wmi_buffer output = {};
	int err;

	linuwu_sense_pr_dbg("%s: %d | %d\n", __func__, mode, status);

	if (!wdev)
		return -ENODEV;

	err = wmidev_invoke_method(
		wdev, 0, ACER_WMID_SET_BATTERY_HEALTH_CONTROL_METHODID, &input,
		&output, sizeof(ret));
	if (err) {
		pr_err("Unexpected output setting battery health status: %d\n",
		       err);
		goto out;
	}

	if (!output.data || output.length < sizeof(ret)) {
		err = -EIO;
		goto out;
	}
	memcpy(&ret, output.data, sizeof(ret));

	if (le16_to_cpu(ret.uReturn) != 0) {
		pr_err("Failed to set battery health status: 0x%x\n",
		       le16_to_cpu(ret.uReturn));
		err = -EIO;
		goto out;
	}

out:
	kfree(output.data);
	return err;
}

int linuwu_sense_battery_get_mode(struct acer_wmi *acer,
				  enum linuwu_sense_battery_mode mode,
				  int *enabled)
{
	struct wmi_device *wdev;
	int err;

	if (!acer || !enabled)
		return -EINVAL;

	mutex_lock(&acer->lock);
	wdev = linuwu_sense_endpoint_get_locked(acer,
						ACER_WMI_GUID_WMID_BATTERY);
	err = ls_battery_get_mode(wdev, mode, enabled);
	mutex_unlock(&acer->lock);

	return err;
}

int linuwu_sense_battery_set_mode(struct acer_wmi *acer,
				  enum linuwu_sense_battery_mode mode,
				  u8 status)
{
	struct wmi_device *wdev;
	int err;

	if (!acer)
		return -EINVAL;

	mutex_lock(&acer->lock);
	wdev = linuwu_sense_endpoint_get_locked(acer,
						ACER_WMI_GUID_WMID_BATTERY);
	err = ls_battery_set_mode(wdev, mode, status);
	mutex_unlock(&acer->lock);

	return err;
}
