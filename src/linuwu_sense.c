// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *  Acer WMI Laptop Extras
 *
 *  Copyright (C) 2007-2009	Carlos Corbacho <carlos@strangeworlds.co.uk>
 *
 *  Based on acer_acpi:
 *    Copyright (C) 2005-2007	E.M. Smith
 *    Copyright (C) 2007-2008	Carlos Corbacho <cathectic@gmail.com>
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/bitops.h>
#include <linux/debugfs.h>
#include <linux/device.h>
#include <linux/dmi.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/types.h>
#include <linux/wmi.h>

#include "linuwu_sense.h"
#include "linuwu_sense_apge.h"
#include "linuwu_sense_battery.h"
#include "linuwu_sense_battery_psy.h"
#include "linuwu_sense_config.h"
#include "linuwu_sense_event.h"
#include "linuwu_sense_fan.h"
#include "linuwu_sense_feature.h"
#include "linuwu_sense_gaming.h"
#include "linuwu_sense_hwmon.h"
#include "linuwu_sense_input.h"
#include "linuwu_sense_keyboard.h"
#include "linuwu_sense_profile.h"
#include "linuwu_sense_quirks.h"
#include "linuwu_sense_sysfs.h"

MODULE_AUTHOR("Carlos Corbacho");
MODULE_DESCRIPTION("Acer Laptop WMI Extras Driver");
MODULE_LICENSE("GPL");

/*
 * Acer ACPI method GUIDs used by the Predator/Nitro interface
 */
#define WMID_GUID3 "61EF69EA-865C-4BC3-A502-A0DEBA0CB531"
#define WMID_GUID4 "7A4DDFE7-5B5D-40B4-8595-4408E0CC7F56"
#define WMID_GUID5 "79772EC5-04B1-4bfd-843C-61E7F77B6CC9"

/*
 * Acer ACPI event GUIDs
 */
#define ACERWMID_EVENT_GUID "676AA15E-6A47-4D9F-A2CC-1E6D18D14026"

void linuwu_sense_dbg(struct device *dev, const char *fmt, ...)
{
	struct va_format vaf;
	va_list args;

	va_start(args, fmt);
	vaf.fmt = fmt;
	vaf.va = &args;

	if (linuwu_sense_config_test_mode())
		dev_info(dev, "%pV", &vaf);
	else
		dev_dbg(dev, "%pV", &vaf);

	va_end(args);
}

void linuwu_sense_pr_dbg(const char *fmt, ...)
{
	struct va_format vaf;
	va_list args;

	va_start(args, fmt);
	vaf.fmt = fmt;
	vaf.va = &args;

	if (linuwu_sense_config_test_mode())
		pr_info("%pV", &vaf);
	else
		pr_debug("%pV", &vaf);

	va_end(args);
}

/*
 * Per WMI device state. Every matching WMI device that claimed its GUID gets
 * its own instance of this structure, bound to the WMI device via
 * dev_set_drvdata().
 */
struct acer_wmi_wdev {
	struct acer_wmi *acer;
	enum acer_wmi_guid guid;
};

/*
 * Registry of the driver states, one entry per WMI bus device. New entries
 * are created during WMI device probing and removed again once the last WMI
 * device of an instance is gone, or when the driver is unloaded.
 */
static LIST_HEAD(acer_wmi_instances);
static DEFINE_MUTEX(acer_wmi_instances_lock);
static bool acer_wmi_shutting_down;

/*
 * Model quirks of the running machine, selected once at module load. The
 * module refuses to initialize when no entry matches.
 */
static const struct linuwu_sense_quirks *acer_wmi_quirks;

/*
 * A frontend failed to register. The hardware verification remains available
 * for diagnostics, while the feature manager removes it from the published
 * interface set.
 */
static void ls_publish_failed(struct acer_wmi *acer, u32 feature, int err)
{
	linuwu_sense_feature_publish_failed(acer, feature, err);
}

/*
 * Resolve the WMI device that claimed @guid. See linuwu_sense.h for the
 * locking contract.
 */
struct wmi_device *linuwu_sense_endpoint_get_locked(struct acer_wmi *acer,
						     enum acer_wmi_guid guid)
{
	if (WARN_ON_ONCE(!acer || (unsigned int)guid >= ACER_WMI_GUID_COUNT))
		return NULL;

	lockdep_assert_held(&acer->lock);

	return acer->wdevs[guid];
}

bool linuwu_sense_endpoint_is_available(struct acer_wmi *acer,
					enum acer_wmi_guid guid)
{
	bool available;

	if (!acer || (unsigned int)guid >= ACER_WMI_GUID_COUNT)
		return false;

	mutex_lock(&acer->lock);
	available = !!acer->wdevs[guid];
	mutex_unlock(&acer->lock);

	return available;
}

/*
 * Snapshot the claimed endpoints. The caller must hold acer->lock so that the
 * bitmap cannot change while it is collected.
 */
static unsigned long ls_endpoints_present(struct acer_wmi *acer)
{
	unsigned long present = 0;
	enum acer_wmi_guid guid;

	lockdep_assert_held(&acer->lock);

	for (guid = 0; guid < ACER_WMI_GUID_COUNT; guid++)
		if (acer->wdevs[guid])
			present |= BIT(guid);

	return present;
}

/*
 * Record the result of a feature verification. A feature needs a definite
 * positive result to become available. Any failure leaves it disabled.
 */
static void acer_wmi_notify(struct wmi_device *wdev,
			    const struct wmi_buffer *data)
{
	struct acer_wmi_wdev *wdev_data = dev_get_drvdata(&wdev->dev);
	struct acer_wmi *acer;
	struct linuwu_sense_event event;
	int err;

	if (!wdev_data || wdev_data->guid != ACER_WMI_GUID_EVENT)
		return;

	acer = wdev_data->acer;
	if (!acer)
		return;

	err = linuwu_sense_event_parse(data, &event);
	if (err) {
		linuwu_sense_dbg(&wdev->dev,
				 "unknown event buffer length %zu\n",
				 data->length);
		return;
	}

	mutex_lock(&acer->event_lock);
	if (!acer->ready) {
		mutex_unlock(&acer->event_lock);
		return;
	}

	switch (event.type) {
	case LINUWU_SENSE_EVENT_HOTKEY:
		linuwu_sense_dbg(&wdev->dev, "hotkey %u, device state 0x%x\n",
				 event.key_num, event.device_state);
		linuwu_sense_input_report_hotkey(acer, event.key_num,
						 event.device_state);
		break;
	case LINUWU_SENSE_EVENT_PROFILE_CYCLE:
		if (linuwu_sense_feature_is_effective(
			    acer, LS_FEAT_THERMAL_PROFILE))
			linuwu_sense_profile_cycle(acer);
		break;
	case LINUWU_SENSE_EVENT_POWER_SOURCE:
		if (linuwu_sense_quirks_has_interface(
			    acer, LS_INTERFACE_PREDATOR_SENSE) &&
		    linuwu_sense_feature_is_effective(acer,
						      LS_FEAT_THERMAL_PROFILE))
			linuwu_sense_profile_power_source_changed(acer,
								  event.on_ac);
		break;
	case LINUWU_SENSE_EVENT_BATTERY_BOOST:
		break;
	case LINUWU_SENSE_EVENT_CALIBRATION:
		if (linuwu_sense_feature_is_effective(
			    acer, LS_FEAT_BATTERY_CALIBRATION)) {
			err = linuwu_sense_battery_set_mode(
				acer, LINUWU_SENSE_BATTERY_MODE_CALIBRATION,
				event.enabled);
			if (!err)
				linuwu_sense_feature_note_write(
					acer, LS_FEAT_BATTERY_CALIBRATION);
			if (err)
				dev_err(&wdev->dev,
					"error changing calibration state: %d\n",
					err);
		}
		break;
	default:
		linuwu_sense_dbg(&wdev->dev, "unknown event type %d\n",
				 event.type);
		break;
	}

	mutex_unlock(&acer->event_lock);
}

/*
 * Platform device
 */

/*
 * Clear the shared frontend pointers. This action is registered before any
 * frontend resource is allocated, so devres releases it last, after every
 * frontend was unregistered and its state released. Until then a frontend
 * callback may still dereference these pointers, so they must stay valid.
 */
static void acer_platform_frontends_released(void *data)
{
	struct acer_wmi *acer = data;

	acer->input = NULL;
	acer->keyboard = NULL;
	acer->profile = NULL;
}

/*
 * Publish the userspace frontends of an instance. Called by the logical
 * platform device probe, which acer_wmi_instance_setup() triggers after the
 * endpoint topology was confirmed and the firmware side was initialized.
 *
 * Optional frontends are best effort: a failure is logged and the matching
 * feature is cleared, but it never makes the whole aggregate unusable. Only
 * the devres setup itself is fatal.
 *
 * Event handling (@ready) is enabled last, once every frontend is published.
 */
static int acer_platform_probe(struct platform_device *pdev)
{
	struct acer_wmi *acer = platform_get_drvdata(pdev);
	int err;

	if (!acer)
		return -ENODEV;

	acer->platform_probe_ok = false;

	err = devm_add_action_or_reset(&pdev->dev,
				       acer_platform_frontends_released, acer);
	if (err)
		return err;

	err = linuwu_sense_input_init(acer);
	if (err)
		dev_warn(&pdev->dev, "input frontend disabled: %d\n", err);

	if (linuwu_sense_feature_is_effective(acer, LS_FEAT_THERMAL_PROFILE)) {
		err = linuwu_sense_profile_init(acer);
		if (err) {
			dev_warn(&pdev->dev,
				 "platform profile frontend disabled: %d\n",
				 err);
			ls_publish_failed(acer, LS_FEAT_THERMAL_PROFILE, err);
		}
	}

	if (linuwu_sense_fan_control_supported(acer)) {
		err = linuwu_sense_fan_start(acer);

		/*
		 * The read verification is enough to expose fan control. The
		 * initial mode write is only an attempt to put the fans into a
		 * known state; if it fails, leave the feature available and let
		 * a later write report the firmware error. The controllable
		 * channels stay the ones the read verification found, not the
		 * subset that happened to accept this write.
		 */
		if (err)
			dev_warn(
				&pdev->dev,
				"fan mode init failed (%d), writes will report errors\n",
				err);
	}

	linuwu_sense_sysfs_init(acer);

	if (linuwu_sense_feature_is_effective(acer, LS_FEAT_KEYBOARD_4ZONE)) {
		err = linuwu_sense_keyboard_init(acer);
		if (err) {
			dev_warn(&pdev->dev, "keyboard frontend disabled: %d\n",
				 err);
			ls_publish_failed(acer, LS_FEAT_KEYBOARD_4ZONE, err);
		}
	}

	if (linuwu_sense_feature_is_effective(acer, LS_FEAT_BATTERY_HEALTH)) {
		err = linuwu_sense_battery_psy_init(acer);
		if (err) {
			dev_warn(&pdev->dev,
				 "battery health frontend disabled: %d\n", err);
			ls_publish_failed(acer, LS_FEAT_BATTERY_HEALTH, err);
		}
	}

	/*
	 * The hwmon frontend provides the sensor readings and the fan control:
	 * register it when the machine has at least one of them.
	 */
	if (linuwu_sense_feature_is_effective(acer, LS_FEAT_FAN_TACH) ||
	    linuwu_sense_fan_control_supported(acer)) {
		err = linuwu_sense_hwmon_init(acer, acer->dev);
		if (err) {
			dev_warn(&pdev->dev, "hwmon frontend disabled: %d\n",
				 err);
			ls_publish_failed(acer, LS_FEAT_FAN_TACH, err);
			ls_publish_failed(acer, LS_FEAT_FAN_CONTROL, err);
		}
	}

	mutex_lock(&acer->event_lock);
	acer->ready = true;
	mutex_unlock(&acer->event_lock);

	/*
	 * All frontends are published and event handling is enabled: report
	 * the logical device as successfully probed.
	 */
	acer->platform_probe_ok = true;

	return 0;
}

static void acer_platform_remove(struct platform_device *pdev)
{
	struct acer_wmi *acer = platform_get_drvdata(pdev);
	int err;

	if (!acer)
		return;

	/*
	 * Stop the WMI notify path. acer->ready only closes the event path;
	 * the sysfs, LED and platform profile callbacks are stopped later by
	 * their own devres release actions, so the frontend pointers must
	 * stay valid until then.
	 */
	mutex_lock(&acer->event_lock);
	acer->ready = false;
	mutex_unlock(&acer->event_lock);

	/*
	 * Hand the fans back to the firmware before the frontends disappear.
	 * The hwmon device is devres-managed and stays live until after this
	 * callback returned, so fan.control_stopped closes the window in which
	 * a concurrent hwmon write could enter manual mode again.
	 */
	err = linuwu_sense_fan_shutdown(acer);

	if (err && err != -ENODEV)
		dev_warn(&pdev->dev, "unable to restore fan mode: %d\n", err);

	/*
	 * All remaining resources (input, hwmon, platform profile, LED
	 * devices and sysfs groups) are devres-managed and stay live until
	 * the driver core releases them after this callback returned. Their
	 * callbacks may still dereference the state behind acer->input,
	 * acer->keyboard and acer->profile, so the pointers must not be
	 * cleared here. The devres action registered first in probe clears
	 * them once every frontend has been unregistered.
	 */
}

/*
 * The logical platform device and its driver are named after this driver
 * instead of "acer-wmi": the upstream acer-wmi driver registers a platform
 * driver of that name, and two drivers with the same name can never be
 * registered on the platform bus at the same time. The unique name keeps this
 * driver independent of the acer-wmi driver's load state.
 */
static struct platform_driver acer_platform_driver = {
	.driver = {
		.name = "linuwu-sense",
	},
	.probe = acer_platform_probe,
	.remove = acer_platform_remove,
};

/*
 * WMI device handling
 *
 * A WMI bus device of an Acer Predator/Nitro laptop exposes the Acer
 * interface as several WMI devices with different GUIDs. The driver uses one
 * device per GUID, but none of them is required for the aggregate to exist:
 * every feature declares the endpoints it needs, and a feature whose endpoints
 * are missing is deferred while the other features keep working. The event
 * endpoint only provides the hotkey input frontend.
 *
 * The WMI core guarantees that all WMI devices of a WMI bus device are
 * registered before any of them is probed: wmi_add_device() adds a device link
 * from each WMI device to the platform device which owns the _WDG block, and
 * such a consumer is not probed before the supplier finished probing.
 *
 * An endpoint that disappears after the aggregate was set up does not tear
 * the aggregate down: the operations that need it fail with -ENODEV while the
 * remaining frontends keep working. The aggregate itself is only released
 * together with the last WMI device of its WMI bus device.
 */
struct acer_wmi_endpoint {
	enum acer_wmi_guid guid;
	const char *name;
	const char *guid_string;
};

static const struct acer_wmi_endpoint
acer_wmi_endpoints[ACER_WMI_GUID_COUNT] = {
	[ACER_WMI_GUID_WMID_APGE] = {
		.guid = ACER_WMI_GUID_WMID_APGE,
		.name = "APGE",
		.guid_string = WMID_GUID3,
	},
	[ACER_WMI_GUID_WMID_GAMING] = {
		.guid = ACER_WMI_GUID_WMID_GAMING,
		.name = "GAMING",
		.guid_string = WMID_GUID4,
	},
	[ACER_WMI_GUID_WMID_BATTERY] = {
		.guid = ACER_WMI_GUID_WMID_BATTERY,
		.name = "BATTERY",
		.guid_string = WMID_GUID5,
	},
	[ACER_WMI_GUID_EVENT] = {
		.guid = ACER_WMI_GUID_EVENT,
		.name = "EVENT",
		.guid_string = ACERWMID_EVENT_GUID,
	},
};

static const struct wmi_device_id acer_wmi_id_table[] = {
	{
		.guid_string = WMID_GUID3,
		.context = &acer_wmi_endpoints[ACER_WMI_GUID_WMID_APGE],
	},
	{
		.guid_string = WMID_GUID4,
		.context = &acer_wmi_endpoints[ACER_WMI_GUID_WMID_GAMING],
	},
	{
		.guid_string = WMID_GUID5,
		.context = &acer_wmi_endpoints[ACER_WMI_GUID_WMID_BATTERY],
	},
	{
		.guid_string = ACERWMID_EVENT_GUID,
		.context = &acer_wmi_endpoints[ACER_WMI_GUID_EVENT],
	},
	{}
};
MODULE_DEVICE_TABLE(wmi, acer_wmi_id_table);

static int acer_wmi_instance_setup(struct acer_wmi *acer);

/*
 * The Acer GUIDs exposed by one WMI bus device.
 */
struct acer_wmi_topology {
	/* Bitmap of the GUIDs exposed below the WMI bus device. */
	unsigned long guids;
	/* Number of distinct GUIDs in @guids. */
	unsigned int endpoints;
	/* Number of matching WMI devices below the WMI bus device. */
	unsigned int devices;
};

static int acer_wmi_topology_scan(struct device *dev, void *data)
{
	struct acer_wmi_topology *topo = data;
	const char *name = dev_name(dev);
	const struct wmi_device_id *id;

	for (id = acer_wmi_id_table; id->guid_string[0]; id++) {
		const struct acer_wmi_endpoint *endpoint = id->context;

		if (strncasecmp(name, id->guid_string, strlen(id->guid_string)))
			continue;

		if (!test_and_set_bit(endpoint->guid, &topo->guids))
			topo->endpoints++;

		topo->devices++;

		break;
	}

	return 0;
}

static struct acer_wmi *acer_wmi_instance_find(struct device *parent)
{
	struct acer_wmi *acer;

	lockdep_assert_held(&acer_wmi_instances_lock);

	list_for_each_entry(acer, &acer_wmi_instances, node)
		if (acer->parent == parent)
			return acer;

	return NULL;
}

static struct acer_wmi *
acer_wmi_instance_create(struct device *parent,
			 const struct acer_wmi_topology *topo)
{
	struct acer_wmi *acer;

	lockdep_assert_held(&acer_wmi_instances_lock);

	/*
	 * The state is shared by all WMI devices of this WMI bus device and
	 * its lifetime is owned by the driver instance, not by any of those
	 * devices: it is freed once the last WMI device of this instance has
	 * been removed (or at module exit). The WMI core guarantees that no
	 * notify callback can run before or after the driver's remove
	 * callbacks, and the platform device is unregistered synchronously
	 * before the state is freed.
	 */
	acer = kzalloc_obj(struct acer_wmi);
	if (!acer)
		return NULL;

	acer->parent = parent;
	acer->quirks = acer_wmi_quirks;
	acer->endpoints_expected = topo->endpoints;
	acer->probes_expected = topo->devices;
	mutex_init(&acer->lock);
	mutex_init(&acer->event_lock);
	INIT_LIST_HEAD(&acer->node);

	if (linuwu_sense_features_init(
		    acer, linuwu_sense_config_disabled_features(),
		    linuwu_sense_quirks_denied_features(acer)))
		goto err_destroy_locks;
	if (linuwu_sense_fan_init(acer))
		goto err_features;

	list_add_tail(&acer->node, &acer_wmi_instances);
	return acer;

err_features:
	linuwu_sense_features_exit(acer);
err_destroy_locks:
	mutex_destroy(&acer->lock);
	mutex_destroy(&acer->event_lock);
	kfree(acer);
	return NULL;
}

/*
 * Claim the endpoint @guid for @wdev. A GUID identifies a WMI device type,
 * not a unique device: the WMI bus allows several WMI devices to share a GUID
 * and the WMI core only makes a driver with no_singleton bind all of them.
 * This driver uses one device per GUID, so the first device to bind claims
 * the GUID and every further device of the same GUID is refused.
 *
 * The caller must hold acer->lock, so that the claim is serialized with every
 * lookup of acer->wdevs[].
 */
static bool acer_wmi_endpoint_claim(struct acer_wmi *acer,
				    enum acer_wmi_guid guid,
				    struct wmi_device *wdev)
{
	lockdep_assert_held(&acer->lock);

	if (acer->wdevs[guid])
		return false;

	acer->wdevs[guid] = wdev;
	acer->wdev_count++;

	return true;
}

/*
 * Release a claim. The claim is never handed over to another WMI device with
 * the same GUID: a replacement would silently change the device used for the
 * firmware method invocations. The caller must hold acer->lock.
 */
static void acer_wmi_endpoint_release(struct acer_wmi *acer,
				      enum acer_wmi_guid guid,
				      struct wmi_device *wdev)
{
	lockdep_assert_held(&acer->lock);

	if (acer->wdevs[guid] != wdev)
		return;

	acer->wdevs[guid] = NULL;
	acer->wdev_count--;
}

/*
 * Remove the platform-facing interfaces of an instance while keeping the
 * shared state allocated: the WMI devices of the instance still reference it
 * through wdev_data->acer.
 */
static void acer_wmi_instance_deactivate(struct acer_wmi *acer)
{
	lockdep_assert_held(&acer_wmi_instances_lock);

	if (acer->pdev) {
		platform_device_unregister(acer->pdev);
		acer->pdev = NULL;
		acer->dev = NULL;
	}
}

/*
 * Free an instance which has no bound WMI device left. The WMI core
 * guarantees that notify callbacks are synchronized with the driver's remove
 * callbacks, and platform_device_unregister() drains the sysfs and subsystem
 * resources synchronously, so no reference can be left behind here.
 */
static void acer_wmi_instance_free(struct acer_wmi *acer)
{
	lockdep_assert_held(&acer_wmi_instances_lock);

	acer_wmi_instance_deactivate(acer);
	list_del_init(&acer->node);
	linuwu_sense_fan_exit(acer);
	linuwu_sense_features_exit(acer);
	mutex_destroy(&acer->lock);
	mutex_destroy(&acer->event_lock);
	kfree(acer);
}

/*
 * An instance may only be released once no endpoint is claimed any more and
 * every matching WMI device of its WMI bus device has been probed: only then
 * no later probe can still reference it. The caller must hold
 * acer_wmi_instances_lock.
 */
static bool acer_wmi_instance_is_exhausted(const struct acer_wmi *acer)
{
	return !acer->wdev_count && acer->probes_seen >= acer->probes_expected;
}

static void acer_wmi_instance_drop(struct acer_wmi *acer)
{
	lockdep_assert_held(&acer_wmi_instances_lock);

	if (acer_wmi_instance_is_exhausted(acer))
		acer_wmi_instance_free(acer);
}

/*
 * Advance a COLLECTING instance. It is set up once the complete endpoint
 * topology has been claimed, or once every expected probe has run with a
 * subset bound. The latter is not a failure: features whose endpoints are
 * missing are deferred by the setup path and the remaining features keep
 * working. Must be called with acer_wmi_instances_lock held.
 */
static void acer_wmi_instance_advance(struct acer_wmi *acer, struct device *dev)
{
	bool complete = acer->wdev_count == acer->endpoints_expected;
	bool exhausted = acer->probes_seen >= acer->probes_expected;
	int err;

	if (acer->state != ACER_WMI_COLLECTING)
		return;

	/*
	 * Before the last expected probe has run a missing endpoint may still
	 * be a probe that has not happened yet. Once the complete topology is
	 * claimed, or once every probe has run, the endpoint set is final.
	 */
	if (!complete && !exhausted)
		return;

	if (!complete)
		dev_info(
			dev,
			"only %u of %u Acer WMI endpoints bound, setting up with the available subset\n",
			acer->wdev_count, acer->endpoints_expected);

	err = acer_wmi_instance_setup(acer);
	if (err) {
		dev_err(dev, "unable to set up the logical device: %d\n", err);
		acer->state = ACER_WMI_FAILED;
	} else {
		acer->state = ACER_WMI_ACTIVE;
	}
}

static int acer_wmi_wdev_probe(struct wmi_device *wdev, const void *context)
{
	const struct acer_wmi_endpoint *endpoint = context;
	struct acer_wmi_topology topo = {};
	struct acer_wmi_wdev *wdev_data;
	struct acer_wmi *acer;
	int err;

	mutex_lock(&acer_wmi_instances_lock);

	if (acer_wmi_shutting_down) {
		err = -ENODEV;
		goto out_unlock;
	}

	acer = acer_wmi_instance_find(wdev->dev.parent);
	if (!acer) {
		/*
		 * All WMI devices of a WMI bus device are already registered
		 * when the first of them is probed, so the complete topology
		 * is known before the instance is created. It is used to
		 * decide when the endpoint set is final and to set up the
		 * features whose dependencies are present.
		 */
		device_for_each_child(wdev->dev.parent, &topo,
				      acer_wmi_topology_scan);

		acer = acer_wmi_instance_create(wdev->dev.parent, &topo);
		if (!acer) {
			err = -ENOMEM;
			goto out_unlock;
		}
	}

	/*
	 * FAILED is terminal: every expected probe already ran when the
	 * aggregate failed, so this can only be a rebind of an endpoint. It
	 * cannot make the aggregate work again.
	 */
	if (acer->state == ACER_WMI_FAILED) {
		dev_warn(&wdev->dev, "aggregate setup already failed\n");
		err = -ENODEV;
		goto out_unlock;
	}

	acer->probes_seen++;

	wdev_data = devm_kzalloc(&wdev->dev, sizeof(*wdev_data), GFP_KERNEL);
	if (!wdev_data) {
		err = -ENOMEM;
		goto out_maybe_drop;
	}

	wdev_data->acer = acer;
	wdev_data->guid = endpoint->guid;

	mutex_lock(&acer->lock);
	if (!acer_wmi_endpoint_claim(acer, endpoint->guid, wdev)) {
		mutex_unlock(&acer->lock);
		dev_warn(
			&wdev->dev,
			"GUID %s is already claimed by another WMI device, refusing this device\n",
			endpoint->guid_string);
		err = -ENODEV;
		goto out_maybe_drop;
	}
	mutex_unlock(&acer->lock);

	dev_set_drvdata(&wdev->dev, wdev_data);

	if (acer->state == ACER_WMI_ACTIVE) {
		/* Rebind of an endpoint of an already running aggregate. */
		mutex_unlock(&acer_wmi_instances_lock);
		return 0;
	}

	acer_wmi_instance_advance(acer, &wdev->dev);

	mutex_unlock(&acer_wmi_instances_lock);
	return 0;

out_maybe_drop:
	/*
	 * A probe which failed before claiming an endpoint can still be the
	 * last expected one, so the instance state has to advance here too.
	 */
	acer_wmi_instance_advance(acer, &wdev->dev);
	acer_wmi_instance_drop(acer);
out_unlock:
	mutex_unlock(&acer_wmi_instances_lock);
	return err;
}

static void acer_wmi_wdev_remove(struct wmi_device *wdev)
{
	struct acer_wmi_wdev *wdev_data = dev_get_drvdata(&wdev->dev);
	struct acer_wmi *acer;
	int err = 0;

	if (!wdev_data)
		return;

	acer = wdev_data->acer;
	dev_set_drvdata(&wdev->dev, NULL);

	mutex_lock(&acer_wmi_instances_lock);

	/*
	 * Take acer->lock to serialize the claim release with every path that
	 * resolves an endpoint through acer->wdevs[], including the WMI
	 * notify path and the subsystem frontends. The caller of this
	 * function is synchronized with the notify path by the WMI core.
	 */
	mutex_lock(&acer->lock);
	if (wdev_data->guid == ACER_WMI_GUID_WMID_GAMING)
		err = linuwu_sense_fan_endpoint_remove_locked(acer);
	acer_wmi_endpoint_release(acer, wdev_data->guid, wdev);
	mutex_unlock(&acer->lock);

	if (err && err != -ENODEV)
		dev_warn(&wdev->dev, "unable to restore fan mode: %d\n", err);

	/* Drop the instance once it can never be referenced again. */
	acer_wmi_instance_drop(acer);

	mutex_unlock(&acer_wmi_instances_lock);
}

static struct wmi_driver acer_wmi_driver = {
	.driver = {
		.name = "linuwu-sense",
	},
	.id_table = acer_wmi_id_table,
	/*
	 * The event payload is validated in acer_wmi_notify(). A non-zero
	 * value would make the WMI core refuse to bind the event device on
	 * firmware without a _WED method, which would prevent the instance
	 * from ever seeing the complete set of WMI devices.
	 */
	.min_event_size = 0,
	.no_singleton = true,
	.probe = acer_wmi_wdev_probe,
	.remove = acer_wmi_wdev_remove,
	.notify_new = acer_wmi_notify,
};

static int acer_wmi_instance_setup(struct acer_wmi *acer)
{
	struct acer_wmi *other;
	unsigned long endpoints;
	int err, id = PLATFORM_DEVID_NONE;

	lockdep_assert_held(&acer_wmi_instances_lock);

	if (!linuwu_sense_quirks_is_supported(acer))
		return -ENODEV;

	mutex_lock(&acer->lock);
	endpoints = ls_endpoints_present(acer);
	mutex_unlock(&acer->lock);
	linuwu_sense_feature_set_endpoints(acer, endpoints, 0);

	/*
	 * Bring up the firmware side of the Acer interface before probing the
	 * features, matching the order used by the upstream acer-wmi driver.
	 * Some firmware only answers the feature queries once the launch
	 * manager/EC raw mode handshake ran. These handshakes are best effort:
	 * a failure is reported but must not turn the whole aggregate into a
	 * terminal failure.
	 */
	if (linuwu_sense_apge_is_available(acer)) {
		if (linuwu_sense_apge_enable_rf_button(acer))
			dev_warn(acer->parent, "cannot enable RF button\n");

		if (linuwu_sense_config_ec_raw_mode()) {
			if (linuwu_sense_apge_enable_ec_raw(acer))
				dev_warn(acer->parent,
					 "cannot enable EC raw mode\n");
		} else if (linuwu_sense_apge_enable_launch_manager(acer)) {
			dev_warn(acer->parent,
				 "cannot enable launch manager mode\n");
		}
	} else if (linuwu_sense_config_ec_raw_mode()) {
		linuwu_sense_dbg(acer->parent,
				 "no WMID EC raw mode enable method\n");
	}

	linuwu_sense_features_probe(acer);

	linuwu_sense_dbg(
		acer->parent,
		"disabled 0x%x, denied 0x%x, available 0x%x, effective 0x%x\n",
		linuwu_sense_feature_disabled_mask(acer),
		linuwu_sense_feature_denied_mask(acer),
		linuwu_sense_feature_available_mask(acer),
		linuwu_sense_feature_effective_mask(acer));

	/*
	 * Nothing to publish: no feature survived the verification and there
	 * is no event endpoint for the hotkey input. Keep the instance for
	 * the debugfs dump, but do not create an empty platform device.
	 */
	if (!linuwu_sense_feature_effective_mask(acer) &&
	    !(linuwu_sense_feature_endpoints_present(acer) &
	      BIT(ACER_WMI_GUID_EVENT))) {
		linuwu_sense_dbg(
			acer->parent,
			"no usable Acer interface, not publishing a platform device\n");
		return 0;
	}

	/*
	 * Keep a stable device name for the logical device of the only
	 * instance; additional instances get an auto-assigned id.
	 */
	list_for_each_entry(other, &acer_wmi_instances, node) {
		if (other != acer && other->pdev) {
			id = PLATFORM_DEVID_AUTO;
			break;
		}
	}

	acer->pdev = platform_device_alloc("linuwu-sense", id);
	if (!acer->pdev)
		return -ENOMEM;

	platform_set_drvdata(acer->pdev, acer);
	acer->dev = &acer->pdev->dev;

	/*
	 * This probe is triggered synchronously by the platform_device_add()
	 * below, so @platform_probe_ok tells whether the logical device
	 * published all its frontends.
	 */
	acer->platform_probe_ok = false;
	err = platform_device_add(acer->pdev);
	if (err) {
		platform_device_put(acer->pdev);
		acer->pdev = NULL;
		acer->dev = NULL;
		return err;
	}

	if (!acer->platform_probe_ok) {
		/*
		 * The logical device probe failed and released its
		 * devres-managed frontends again, including the action which
		 * clears the shared frontend pointers. Remove the unbound
		 * device so that no incomplete interface stays behind.
		 */
		platform_device_unregister(acer->pdev);
		acer->pdev = NULL;
		acer->dev = NULL;
		return -ENODEV;
	}

	return 0;
}

static void acer_wmi_teardown(void)
{
	struct acer_wmi *acer, *tmp;

	mutex_lock(&acer_wmi_instances_lock);
	acer_wmi_shutting_down = true;

	/*
	 * Unregister the platform devices while all WMI devices are still
	 * bound, so that the frontend teardown runs in the normal order. The
	 * instances themselves stay allocated until the WMI devices have been
	 * removed by wmi_driver_unregister() below.
	 */
	list_for_each_entry_safe(acer, tmp, &acer_wmi_instances, node)
		acer_wmi_instance_deactivate(acer);
	mutex_unlock(&acer_wmi_instances_lock);

	platform_driver_unregister(&acer_platform_driver);
	wmi_driver_unregister(&acer_wmi_driver);

	/*
	 * Drop any leftover registry entry, e.g. for an instance whose WMI
	 * devices never bound to the driver.
	 */
	mutex_lock(&acer_wmi_instances_lock);
	list_for_each_entry_safe(acer, tmp, &acer_wmi_instances, node)
		acer_wmi_instance_free(acer);
	mutex_unlock(&acer_wmi_instances_lock);
}

static const char *ls_probe_state_name(
	const struct linuwu_sense_feature_snapshot *caps, u32 bit)
{
	int index = linuwu_sense_feature_index(bit);

	if (caps->disabled & bit)
		return "disabled";
	if (index < 0 || index >= LS_FEAT_COUNT)
		return "invalid";

	switch (caps->state[index]) {
	case LS_PROBE_NOT_PROBED:
		return "not-probed";
	case LS_PROBE_SUPPORTED:
		return "available";
	case LS_PROBE_UNSUPPORTED:
		return "unavailable";
	case LS_PROBE_INCONCLUSIVE:
		return "unknown";
	case LS_PROBE_DEFERRED:
		return "deferred";
	default:
		return "unknown";
	}
}

static const char *ls_write_state_name(
	const struct linuwu_sense_feature_snapshot *caps, u32 bit)
{
	/* fan_tach is the only feature without a write path. */
	if (bit == LS_FEAT_FAN_TACH)
		return "-";
	if (caps->write_ok & bit)
		return "yes";
	if (caps->available & bit)
		return "unver";
	return "no";
}

static void ls_evidence_show(struct seq_file *m,
			     const struct linuwu_sense_feature_snapshot *caps,
			     const struct linuwu_sense_feature_info *feature)
{
	switch (feature->bit) {
	case LS_FEAT_FAN_TACH:
		seq_printf(m, "sensors=0x%016llx",
			   (unsigned long long)caps->evidence.sensors);
		break;
	case LS_FEAT_FAN_CONTROL:
		seq_printf(m, "fans=0x%02x write=0x%02x ",
			   caps->evidence.fan_read, caps->evidence.fan_write);
		seq_printf(m, "pwm_read=0x%02x pwm_write_readback=0x%02x",
			   caps->evidence.fan_pwm_read,
			   caps->evidence.fan_pwm_write_readback);
		break;
	case LS_FEAT_THERMAL_PROFILE:
		seq_printf(m, "profiles=0x%016lx", caps->evidence.profiles);
		break;
	case LS_FEAT_KEYBOARD_4ZONE:
		seq_printf(m, "backlight_read=%u zones_read=0x%x",
			   caps->evidence.keyboard_backlight_read,
			   caps->evidence.keyboard_zone_read);
		break;
	case LS_FEAT_BATTERY_HEALTH:
		seq_printf(m, "health_read=%u",
			   !!(caps->evidence.battery_read &
			      LS_BATTERY_READ_HEALTH));
		break;
	case LS_FEAT_BATTERY_CALIBRATION:
		seq_printf(m, "calibration_read=%u",
			   !!(caps->evidence.battery_read &
			      LS_BATTERY_READ_CALIBRATION));
		break;
	default:
		seq_puts(m, "-");
		break;
	}
}

static void ls_caps_show_one(struct seq_file *m, struct acer_wmi *acer)
{
	const char *model = dmi_get_system_info(DMI_PRODUCT_NAME);
	struct linuwu_sense_feature_snapshot caps;
	unsigned long live;
	u8 fan_mode_uncertain;
	unsigned int i;

	/*
	 * The stored bitmap is the setup-time snapshot. Report the current
	 * endpoint set too, so a runtime unbind is visible in the dump even
	 * though the verified feature set intentionally stays unchanged.
	 */
	mutex_lock(&acer->lock);
	linuwu_sense_feature_snapshot_locked(acer, &caps);
	live = ls_endpoints_present(acer);
	fan_mode_uncertain = linuwu_sense_fan_mode_uncertain_locked(acer);
	mutex_unlock(&acer->lock);

	seq_printf(m, "device: %s\n",
		   acer->parent ? dev_name(acer->parent) : "unknown");
	seq_printf(m, "model: %s\n", model ? model : "unknown");
	seq_printf(m, "disabled:   0x%08x\n", caps.disabled);
	seq_printf(m, "denied:     0x%08x\n", caps.denied);
	seq_printf(m, "available:  0x%08x\n", caps.available);
	seq_printf(m, "effective:  0x%08x\n", caps.effective);
	seq_printf(
		m,
		"endpoints:  setup 0x%lx, live 0x%lx, required 0x%lx, missing 0x%lx\n",
		caps.endpoints_present, live, caps.endpoints_required,
		caps.endpoints_required & ~live);
	seq_printf(m, "sensors:    0x%016llx\n",
		   (unsigned long long)caps.evidence.sensors);
	seq_printf(m, "profiles:   0x%016lx\n", caps.evidence.profiles);
	seq_printf(m, "fan_mode_uncertain: 0x%02x\n", fan_mode_uncertain);
	seq_puts(m, "\n");

	seq_printf(m, "%-20s %-9s %-12s %-4s %-5s %-5s %-7s %s\n", "feature",
		   "requires", "state", "read", "write", "err", "publish",
		   "evidence");
	for (i = 0; i < linuwu_sense_feature_count(); i++) {
		const struct linuwu_sense_feature_info *feature =
			linuwu_sense_feature_get_info(i);
		int index = linuwu_sense_feature_index(feature->bit);
		int err = 0;

		if (index >= 0 && index < LS_FEAT_COUNT)
			err = caps.last_err[index];

		seq_printf(m, "%-20s 0x%-6lx %-12s %-4s %-5s %-5d %-7d ",
			   feature->name, feature->requires,
			   ls_probe_state_name(&caps, feature->bit),
			   (caps.read_ok & feature->bit) ? "yes" : "no",
			   ls_write_state_name(&caps, feature->bit), err,
			   (index >= 0 && index < LS_FEAT_COUNT) ?
				   caps.publish_err[index] :
				   0);
		ls_evidence_show(m, &caps, feature);
		seq_puts(m, "\n");
	}
	seq_puts(m, "\n");
}

static int linuwu_sense_caps_show(struct seq_file *m, void *v)
{
	struct acer_wmi *acer;

	mutex_lock(&acer_wmi_instances_lock);
	list_for_each_entry(acer, &acer_wmi_instances, node)
		ls_caps_show_one(m, acer);
	mutex_unlock(&acer_wmi_instances_lock);

	return 0;
}
DEFINE_SHOW_ATTRIBUTE(linuwu_sense_caps);

static struct dentry *linuwu_sense_debugfs;

static int __init acer_wmi_init(void)
{
	int err;

	pr_info("loading\n");

	/*
	 * This driver only controls Acer Predator/Nitro machines. Reject
	 * everything else before any WMI device can be bound.
	 */
	acer_wmi_quirks = linuwu_sense_quirks_match();
	if (!acer_wmi_quirks) {
		pr_warn("unsupported hardware, not loading\n");
		return -ENODEV;
	}

	linuwu_sense_config_init();

	linuwu_sense_debugfs = debugfs_create_dir("linuwu_sense", NULL);
	if (!IS_ERR_OR_NULL(linuwu_sense_debugfs))
		debugfs_create_file("capabilities", 0444, linuwu_sense_debugfs,
				    NULL, &linuwu_sense_caps_fops);
	else
		linuwu_sense_debugfs = NULL;

	mutex_lock(&acer_wmi_instances_lock);
	acer_wmi_shutting_down = false;
	mutex_unlock(&acer_wmi_instances_lock);

	err = platform_driver_register(&acer_platform_driver);
	if (err) {
		pr_err("Unable to register platform driver\n");
		goto err_debugfs;
	}

	err = wmi_driver_register(&acer_wmi_driver);
	if (err) {
		pr_err("Unable to register WMI driver\n");
		platform_driver_unregister(&acer_platform_driver);
		goto err_debugfs;
	}

	/*
	 * The instances are created and set up from the WMI device probe
	 * callbacks, so no WMI device has to be present at this point. The
	 * driver core also probes matching WMI devices which appear later.
	 */
	return 0;

err_debugfs:
	debugfs_remove_recursive(linuwu_sense_debugfs);
	linuwu_sense_debugfs = NULL;
	return err;
}

static void __exit acer_wmi_exit(void)
{
	debugfs_remove_recursive(linuwu_sense_debugfs);
	linuwu_sense_debugfs = NULL;
	acer_wmi_teardown();
}

module_init(acer_wmi_init);
module_exit(acer_wmi_exit);
