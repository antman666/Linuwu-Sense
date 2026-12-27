// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *  Linux power_supply frontend for Acer battery charge-limit controls.
 *
 *  The WMI protocol implementation lives in linuwu_sense_battery.c. This
 *  file only attaches the vendor's binary 80/100 percent limit to the
 *  existing ACPI battery power_supply; it does not create a second battery.
 */

#include <acpi/battery.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/power_supply.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/types.h>

#include "linuwu_sense.h"
#include "linuwu_sense_battery.h"
#include "linuwu_sense_feature.h"
#include "linuwu_sense_battery_psy.h"

/*
 * Charge limit extension for the ACPI battery power supply.
 *
 * The firmware only knows two states: limit the charge to 80 percent or do
 * not limit it. They are mapped onto the standard charge_control_end_threshold
 * property, which the power_supply core exposes on the existing battery
 * device.
 */

/* The fixed threshold the firmware limit mode corresponds to. */
#define ACER_BATTERY_LIMIT_THRESHOLD 80
#define ACER_BATTERY_FULL_THRESHOLD 100

struct linuwu_sense_battery_ext {
	struct acpi_battery_hook hook;
	struct acer_wmi *acer;
	struct list_head batteries;
	/* Protects the list of batteries this extension was added to. */
	struct mutex lock;
};

struct linuwu_sense_battery_entry {
	struct list_head node;
	struct power_supply *battery;
};

static int acer_battery_ext_get_property(struct power_supply *psy,
					 const struct power_supply_ext *ext,
					 void *data,
					 enum power_supply_property psp,
					 union power_supply_propval *val)
{
	struct linuwu_sense_battery_ext *battery = data;
	struct acer_wmi *acer = battery->acer;
	int enabled;
	int ret;

	if (psp != POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD)
		return -EINVAL;

	mutex_lock(&acer->lock);
	ret = linuwu_sense_battery_get_mode(
		linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_BATTERY),
		LINUWU_SENSE_BATTERY_MODE_HEALTH, &enabled);
	mutex_unlock(&acer->lock);
	if (ret)
		return ret;

	val->intval = enabled ? ACER_BATTERY_LIMIT_THRESHOLD :
				ACER_BATTERY_FULL_THRESHOLD;
	return 0;
}

static int acer_battery_ext_set_property(struct power_supply *psy,
					 const struct power_supply_ext *ext,
					 void *data,
					 enum power_supply_property psp,
					 const union power_supply_propval *val)
{
	struct linuwu_sense_battery_ext *battery = data;
	struct acer_wmi *acer = battery->acer;
	u8 status;
	int ret;

	if (psp != POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD)
		return -EINVAL;

	if (val->intval < 1 || val->intval > 100)
		return -EINVAL;

	/*
	 * The firmware cannot set an arbitrary threshold, so round the value
	 * to the nearest one it supports: 80 percent or no limit.
	 */
	status = val->intval > 90 ? 0 : 1;

	mutex_lock(&acer->lock);
	ret = linuwu_sense_battery_set_mode(
		linuwu_sense_endpoint_get(acer, ACER_WMI_GUID_WMID_BATTERY),
		LINUWU_SENSE_BATTERY_MODE_HEALTH, status);
	if (!ret)
		linuwu_sense_feature_note_write_locked(acer, LS_FEAT_BATTERY_HEALTH);
	mutex_unlock(&acer->lock);

	if (!ret)
		power_supply_changed(psy);

	return ret;
}

static int acer_battery_ext_property_is_writeable(
	struct power_supply *psy, const struct power_supply_ext *ext,
	void *data, enum power_supply_property psp)
{
	return psp == POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD;
}

static const enum power_supply_property acer_battery_ext_properties[] = {
	POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
};

static const struct power_supply_ext acer_battery_ext = {
	.name = "linuwu-sense",
	.properties = acer_battery_ext_properties,
	.num_properties = ARRAY_SIZE(acer_battery_ext_properties),
	.get_property = acer_battery_ext_get_property,
	.set_property = acer_battery_ext_set_property,
	.property_is_writeable = acer_battery_ext_property_is_writeable,
};

static int acer_battery_add(struct power_supply *psy,
			    struct acpi_battery_hook *hook)
{
	struct linuwu_sense_battery_ext *battery =
		container_of(hook, struct linuwu_sense_battery_ext, hook);
	struct linuwu_sense_battery_entry *entry;
	int ret;

	entry = kzalloc_obj(*entry);
	if (!entry)
		return -ENOMEM;

	ret = power_supply_register_extension(psy, &acer_battery_ext,
					      battery->acer->dev, battery);
	if (ret) {
		kfree(entry);

		/*
		 * Another driver already provides the charge control for this
		 * battery. Skip the battery but keep the hook for the others.
		 */
		if (ret == -EEXIST) {
			dev_warn(&psy->dev,
				 "charge control already provided, skipping\n");
			return 0;
		}

		return ret;
	}

	entry->battery = psy;

	mutex_lock(&battery->lock);
	list_add(&entry->node, &battery->batteries);
	mutex_unlock(&battery->lock);

	return 0;
}

static int acer_battery_remove(struct power_supply *psy,
			       struct acpi_battery_hook *hook)
{
	struct linuwu_sense_battery_ext *battery =
		container_of(hook, struct linuwu_sense_battery_ext, hook);
	struct linuwu_sense_battery_entry *entry, *tmp;
	bool extended = false;

	mutex_lock(&battery->lock);
	list_for_each_entry_safe(entry, tmp, &battery->batteries, node) {
		if (entry->battery != psy)
			continue;

		list_del(&entry->node);
		kfree(entry);
		extended = true;
		break;
	}
	mutex_unlock(&battery->lock);

	if (extended)
		power_supply_unregister_extension(psy, &acer_battery_ext);

	return 0;
}

int linuwu_sense_battery_psy_init(struct acer_wmi *acer)
{
	struct linuwu_sense_battery_ext *battery;
	int err;

	if (!linuwu_sense_feature_is_effective(acer, LS_FEAT_BATTERY_HEALTH))
		return 0;

	battery = devm_kzalloc(acer->dev, sizeof(*battery), GFP_KERNEL);
	if (!battery)
		return -ENOMEM;

	battery->acer = acer;
	battery->hook.name = "Linuwu-Sense Battery Charge Limit";
	battery->hook.add_battery = acer_battery_add;
	battery->hook.remove_battery = acer_battery_remove;
	INIT_LIST_HEAD(&battery->batteries);
	INIT_LIST_HEAD(&battery->hook.list);
	mutex_init(&battery->lock);

	err = devm_battery_hook_register(acer->dev, &battery->hook);
	if (err) {
		dev_err(acer->dev, "Failed to register battery hook: %d\n",
			err);
		return err;
	}

	return 0;
}
