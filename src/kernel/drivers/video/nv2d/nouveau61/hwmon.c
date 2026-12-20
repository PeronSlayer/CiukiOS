/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-nvops final round: the hwmon class core of the nouveau module, for the
 * original nouveau_hwmon.c (Linux v6.1.100, Kbuild nouveau-y, built with
 * CONFIG_HWMON as every distribution kernel builds it).
 *
 * Linux's core is drivers/hwmon/hwmon.c (v6.1.100, sha256
 * ba7b6501ebf82011adf645c731b72a7e69607e15e575c3e81a28e17d3b4ff36c,
 * https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/drivers/hwmon/hwmon.c?h=v6.1.100).
 * What a registration does there is kept here: the chip description becomes
 * one attribute per visible (channel, attribute) pair named by the same
 * templates (hwmon.c:447-639, hwmon_genattr 386-444, hwmon_genattrs 683-720,
 * __hwmon_create_attrs 722-749), the same show/store dispatch to the
 * driver's ops (hwmon_attr_show/_show_string/_store 314-373), the `name`
 * class attribute (68-112), the registration checks of
 * hwmon_device_register_with_info (904-918) and __hwmon_device_register
 * (751-876: name warning, hwmonN id, extra groups after the generated one)
 * and hwmon_device_unregister (968-979).
 *
 * CiukiOS has no sysfs and no device class: device_register's creation of
 * the class and device attribute files (drivers/base/core.c device_add ->
 * device_add_attrs: the class's dev_groups first, then dev->groups, each
 * attribute's mode from the group's is_visible or its own) is this module's
 * attribute registry instead. The owner enumerates and reads it through
 * nv61_attribute_next/read (device.c), always inside the layer's call
 * context (linuxdrm_call), the context nouveau's show callbacks reach nvkm
 * from. Thermal-zone registration (hwmon.c:146-303) needs CONFIG_THERMAL_OF
 * and an OF node, which an x86 PCI GPU never has; no trace events
 * (CONFIG_TRACEPOINTS is off in the layer). */
#include "port.h"
#include <linux/hwmon.h>
#include <linux/hwmon-sysfs.h>
#include "hwmon.h"

#define HWMON_ID_PREFIX "hwmon"
#define HWMON_ID_MAX 32                      /* ids hwmon0..hwmon31 (ida in Linux) */
#define MAX_SYSFS_ATTR_NAME_LENGTH	32

struct hwmon_device {
	const char *name;
	struct device dev;
	const struct hwmon_chip_info *chip;
	struct attribute_group group;
	const struct attribute_group **groups;
	int id;
	struct list_head link;               /* the module's hwmon devices */
};
#define to_hwmon_device(d) container_of(d, struct hwmon_device, dev)

struct hwmon_device_attribute {
	struct device_attribute dev_attr;
	const struct hwmon_ops *ops;
	enum hwmon_sensor_types type;
	u32 attr;
	int index;
	char name[MAX_SYSFS_ATTR_NAME_LENGTH];
};
#define to_hwmon_attr(d) container_of(d, struct hwmon_device_attribute, dev_attr)
#define to_dev_attr(a) container_of(a, struct device_attribute, attr)

/* One registered attribute file (device_add_attrs' sysfs entry). */
struct nv61_hwmon_file {
	struct list_head link;
	u32 id;
	struct hwmon_device *hwdev;
	struct attribute *attr;
	umode_t mode;
};

static LIST_HEAD(hwmon_devices);
static LIST_HEAD(hwmon_files);
static u32 hwmon_ids;                        /* allocated hwmonN ids */
static u32 hwmon_next_file = 1;              /* attribute ids, never reused in a boot */
static struct nv61_hwmon_stats hwmon_stats;

/* hwmon.c:68-112: the class attributes. */
static ssize_t
name_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%s\n", to_hwmon_device(dev)->name);
}
static DEVICE_ATTR_RO(name);

static umode_t hwmon_dev_attr_is_visible(struct hwmon_device *hdev, struct attribute *attr)
{
	if (attr == &dev_attr_name.attr && hdev->name == NULL)
		return 0;
	return attr->mode;
}

/* hwmon.c:114-125 and the release of 127-136 (no label: an x86 PCI GPU has
 * no firmware "label" property, device_property_present is false). */
static void hwmon_free_attrs(struct attribute **attrs)
{
	int i;

	for (i = 0; attrs[i]; i++) {
		struct device_attribute *dattr = to_dev_attr(attrs[i]);
		struct hwmon_device_attribute *hattr = to_hwmon_attr(dattr);

		kfree(hattr);
	}
	kfree(attrs);
}

static void hwmon_dev_release(struct hwmon_device *hwdev)
{
	if (hwdev->group.attrs)
		hwmon_free_attrs(hwdev->group.attrs);
	kfree(hwdev->groups);
	kfree(hwdev);
}

static int hwmon_attr_base(enum hwmon_sensor_types type)
{
	if (type == hwmon_in || type == hwmon_intrusion)
		return 0;
	return 1;
}

static ssize_t hwmon_attr_show(struct device *dev,
			       struct device_attribute *devattr, char *buf)
{
	struct hwmon_device_attribute *hattr = to_hwmon_attr(devattr);
	long val;
	int ret;

	ret = hattr->ops->read(dev, hattr->type, hattr->attr, hattr->index,
			       &val);
	if (ret < 0)
		return ret;

	return sprintf(buf, "%ld\n", val);
}

static ssize_t hwmon_attr_show_string(struct device *dev,
				      struct device_attribute *devattr,
				      char *buf)
{
	struct hwmon_device_attribute *hattr = to_hwmon_attr(devattr);
	const char *s;
	int ret;

	ret = hattr->ops->read_string(dev, hattr->type, hattr->attr,
				      hattr->index, &s);
	if (ret < 0)
		return ret;

	return sprintf(buf, "%s\n", s);
}

static ssize_t hwmon_attr_store(struct device *dev,
				struct device_attribute *devattr,
				const char *buf, size_t count)
{
	struct hwmon_device_attribute *hattr = to_hwmon_attr(devattr);
	long val;
	int ret;

	ret = kstrtol(buf, 10, &val);
	if (ret < 0)
		return ret;

	ret = hattr->ops->write(dev, hattr->type, hattr->attr, hattr->index,
				val);
	if (ret < 0)
		return ret;

	return count;
}

static bool is_string_attr(enum hwmon_sensor_types type, u32 attr)
{
	return (type == hwmon_temp && attr == hwmon_temp_label) ||
	       (type == hwmon_in && attr == hwmon_in_label) ||
	       (type == hwmon_curr && attr == hwmon_curr_label) ||
	       (type == hwmon_power && attr == hwmon_power_label) ||
	       (type == hwmon_energy && attr == hwmon_energy_label) ||
	       (type == hwmon_humidity && attr == hwmon_humidity_label) ||
	       (type == hwmon_fan && attr == hwmon_fan_label);
}

static struct attribute *hwmon_genattr(const void *drvdata,
				       enum hwmon_sensor_types type,
				       u32 attr,
				       int index,
				       const char *template,
				       const struct hwmon_ops *ops)
{
	struct hwmon_device_attribute *hattr;
	struct device_attribute *dattr;
	struct attribute *a;
	umode_t mode;
	const char *name;
	bool is_string = is_string_attr(type, attr);

	/* The attribute is invisible if there is no template string */
	if (!template)
		return ERR_PTR(-ENOENT);

	mode = ops->is_visible(drvdata, type, attr, index);
	if (!mode)
		return ERR_PTR(-ENOENT);

	if ((mode & 0444) && ((is_string && !ops->read_string) ||
				 (!is_string && !ops->read)))
		return ERR_PTR(-EINVAL);
	if ((mode & 0222) && !ops->write)
		return ERR_PTR(-EINVAL);

	hattr = kzalloc(sizeof(*hattr), GFP_KERNEL);
	if (!hattr)
		return ERR_PTR(-ENOMEM);

	if (type == hwmon_chip) {
		name = template;
	} else {
		scnprintf(hattr->name, sizeof(hattr->name), template,
			  index + hwmon_attr_base(type));
		name = hattr->name;
	}

	hattr->type = type;
	hattr->attr = attr;
	hattr->index = index;
	hattr->ops = ops;

	dattr = &hattr->dev_attr;
	dattr->show = is_string ? hwmon_attr_show_string : hwmon_attr_show;
	dattr->store = hwmon_attr_store;

	a = &dattr->attr;
	a->name = name;
	a->mode = mode;

	return a;
}

/*
 * Chip attributes are not attribute templates but actual sysfs attributes.
 * See hwmon_genattr() for special handling.
 */
static const char * const hwmon_chip_attrs[] = {
	[hwmon_chip_temp_reset_history] = "temp_reset_history",
	[hwmon_chip_in_reset_history] = "in_reset_history",
	[hwmon_chip_curr_reset_history] = "curr_reset_history",
	[hwmon_chip_power_reset_history] = "power_reset_history",
	[hwmon_chip_update_interval] = "update_interval",
	[hwmon_chip_alarms] = "alarms",
	[hwmon_chip_samples] = "samples",
	[hwmon_chip_curr_samples] = "curr_samples",
	[hwmon_chip_in_samples] = "in_samples",
	[hwmon_chip_power_samples] = "power_samples",
	[hwmon_chip_temp_samples] = "temp_samples",
};

static const char * const hwmon_temp_attr_templates[] = {
	[hwmon_temp_enable] = "temp%d_enable",
	[hwmon_temp_input] = "temp%d_input",
	[hwmon_temp_type] = "temp%d_type",
	[hwmon_temp_lcrit] = "temp%d_lcrit",
	[hwmon_temp_lcrit_hyst] = "temp%d_lcrit_hyst",
	[hwmon_temp_min] = "temp%d_min",
	[hwmon_temp_min_hyst] = "temp%d_min_hyst",
	[hwmon_temp_max] = "temp%d_max",
	[hwmon_temp_max_hyst] = "temp%d_max_hyst",
	[hwmon_temp_crit] = "temp%d_crit",
	[hwmon_temp_crit_hyst] = "temp%d_crit_hyst",
	[hwmon_temp_emergency] = "temp%d_emergency",
	[hwmon_temp_emergency_hyst] = "temp%d_emergency_hyst",
	[hwmon_temp_alarm] = "temp%d_alarm",
	[hwmon_temp_lcrit_alarm] = "temp%d_lcrit_alarm",
	[hwmon_temp_min_alarm] = "temp%d_min_alarm",
	[hwmon_temp_max_alarm] = "temp%d_max_alarm",
	[hwmon_temp_crit_alarm] = "temp%d_crit_alarm",
	[hwmon_temp_emergency_alarm] = "temp%d_emergency_alarm",
	[hwmon_temp_fault] = "temp%d_fault",
	[hwmon_temp_offset] = "temp%d_offset",
	[hwmon_temp_label] = "temp%d_label",
	[hwmon_temp_lowest] = "temp%d_lowest",
	[hwmon_temp_highest] = "temp%d_highest",
	[hwmon_temp_reset_history] = "temp%d_reset_history",
	[hwmon_temp_rated_min] = "temp%d_rated_min",
	[hwmon_temp_rated_max] = "temp%d_rated_max",
};

static const char * const hwmon_in_attr_templates[] = {
	[hwmon_in_enable] = "in%d_enable",
	[hwmon_in_input] = "in%d_input",
	[hwmon_in_min] = "in%d_min",
	[hwmon_in_max] = "in%d_max",
	[hwmon_in_lcrit] = "in%d_lcrit",
	[hwmon_in_crit] = "in%d_crit",
	[hwmon_in_average] = "in%d_average",
	[hwmon_in_lowest] = "in%d_lowest",
	[hwmon_in_highest] = "in%d_highest",
	[hwmon_in_reset_history] = "in%d_reset_history",
	[hwmon_in_label] = "in%d_label",
	[hwmon_in_alarm] = "in%d_alarm",
	[hwmon_in_min_alarm] = "in%d_min_alarm",
	[hwmon_in_max_alarm] = "in%d_max_alarm",
	[hwmon_in_lcrit_alarm] = "in%d_lcrit_alarm",
	[hwmon_in_crit_alarm] = "in%d_crit_alarm",
	[hwmon_in_rated_min] = "in%d_rated_min",
	[hwmon_in_rated_max] = "in%d_rated_max",
};

static const char * const hwmon_curr_attr_templates[] = {
	[hwmon_curr_enable] = "curr%d_enable",
	[hwmon_curr_input] = "curr%d_input",
	[hwmon_curr_min] = "curr%d_min",
	[hwmon_curr_max] = "curr%d_max",
	[hwmon_curr_lcrit] = "curr%d_lcrit",
	[hwmon_curr_crit] = "curr%d_crit",
	[hwmon_curr_average] = "curr%d_average",
	[hwmon_curr_lowest] = "curr%d_lowest",
	[hwmon_curr_highest] = "curr%d_highest",
	[hwmon_curr_reset_history] = "curr%d_reset_history",
	[hwmon_curr_label] = "curr%d_label",
	[hwmon_curr_alarm] = "curr%d_alarm",
	[hwmon_curr_min_alarm] = "curr%d_min_alarm",
	[hwmon_curr_max_alarm] = "curr%d_max_alarm",
	[hwmon_curr_lcrit_alarm] = "curr%d_lcrit_alarm",
	[hwmon_curr_crit_alarm] = "curr%d_crit_alarm",
	[hwmon_curr_rated_min] = "curr%d_rated_min",
	[hwmon_curr_rated_max] = "curr%d_rated_max",
};

static const char * const hwmon_power_attr_templates[] = {
	[hwmon_power_enable] = "power%d_enable",
	[hwmon_power_average] = "power%d_average",
	[hwmon_power_average_interval] = "power%d_average_interval",
	[hwmon_power_average_interval_max] = "power%d_interval_max",
	[hwmon_power_average_interval_min] = "power%d_interval_min",
	[hwmon_power_average_highest] = "power%d_average_highest",
	[hwmon_power_average_lowest] = "power%d_average_lowest",
	[hwmon_power_average_max] = "power%d_average_max",
	[hwmon_power_average_min] = "power%d_average_min",
	[hwmon_power_input] = "power%d_input",
	[hwmon_power_input_highest] = "power%d_input_highest",
	[hwmon_power_input_lowest] = "power%d_input_lowest",
	[hwmon_power_reset_history] = "power%d_reset_history",
	[hwmon_power_accuracy] = "power%d_accuracy",
	[hwmon_power_cap] = "power%d_cap",
	[hwmon_power_cap_hyst] = "power%d_cap_hyst",
	[hwmon_power_cap_max] = "power%d_cap_max",
	[hwmon_power_cap_min] = "power%d_cap_min",
	[hwmon_power_min] = "power%d_min",
	[hwmon_power_max] = "power%d_max",
	[hwmon_power_lcrit] = "power%d_lcrit",
	[hwmon_power_crit] = "power%d_crit",
	[hwmon_power_label] = "power%d_label",
	[hwmon_power_alarm] = "power%d_alarm",
	[hwmon_power_cap_alarm] = "power%d_cap_alarm",
	[hwmon_power_min_alarm] = "power%d_min_alarm",
	[hwmon_power_max_alarm] = "power%d_max_alarm",
	[hwmon_power_lcrit_alarm] = "power%d_lcrit_alarm",
	[hwmon_power_crit_alarm] = "power%d_crit_alarm",
	[hwmon_power_rated_min] = "power%d_rated_min",
	[hwmon_power_rated_max] = "power%d_rated_max",
};

static const char * const hwmon_energy_attr_templates[] = {
	[hwmon_energy_enable] = "energy%d_enable",
	[hwmon_energy_input] = "energy%d_input",
	[hwmon_energy_label] = "energy%d_label",
};

static const char * const hwmon_humidity_attr_templates[] = {
	[hwmon_humidity_enable] = "humidity%d_enable",
	[hwmon_humidity_input] = "humidity%d_input",
	[hwmon_humidity_label] = "humidity%d_label",
	[hwmon_humidity_min] = "humidity%d_min",
	[hwmon_humidity_min_hyst] = "humidity%d_min_hyst",
	[hwmon_humidity_max] = "humidity%d_max",
	[hwmon_humidity_max_hyst] = "humidity%d_max_hyst",
	[hwmon_humidity_alarm] = "humidity%d_alarm",
	[hwmon_humidity_fault] = "humidity%d_fault",
	[hwmon_humidity_rated_min] = "humidity%d_rated_min",
	[hwmon_humidity_rated_max] = "humidity%d_rated_max",
};

static const char * const hwmon_fan_attr_templates[] = {
	[hwmon_fan_enable] = "fan%d_enable",
	[hwmon_fan_input] = "fan%d_input",
	[hwmon_fan_label] = "fan%d_label",
	[hwmon_fan_min] = "fan%d_min",
	[hwmon_fan_max] = "fan%d_max",
	[hwmon_fan_div] = "fan%d_div",
	[hwmon_fan_pulses] = "fan%d_pulses",
	[hwmon_fan_target] = "fan%d_target",
	[hwmon_fan_alarm] = "fan%d_alarm",
	[hwmon_fan_min_alarm] = "fan%d_min_alarm",
	[hwmon_fan_max_alarm] = "fan%d_max_alarm",
	[hwmon_fan_fault] = "fan%d_fault",
};

static const char * const hwmon_pwm_attr_templates[] = {
	[hwmon_pwm_input] = "pwm%d",
	[hwmon_pwm_enable] = "pwm%d_enable",
	[hwmon_pwm_mode] = "pwm%d_mode",
	[hwmon_pwm_freq] = "pwm%d_freq",
	[hwmon_pwm_auto_channels_temp] = "pwm%d_auto_channels_temp",
};

static const char * const hwmon_intrusion_attr_templates[] = {
	[hwmon_intrusion_alarm] = "intrusion%d_alarm",
	[hwmon_intrusion_beep]  = "intrusion%d_beep",
};

static const char * const *__templates[] = {
	[hwmon_chip] = hwmon_chip_attrs,
	[hwmon_temp] = hwmon_temp_attr_templates,
	[hwmon_in] = hwmon_in_attr_templates,
	[hwmon_curr] = hwmon_curr_attr_templates,
	[hwmon_power] = hwmon_power_attr_templates,
	[hwmon_energy] = hwmon_energy_attr_templates,
	[hwmon_humidity] = hwmon_humidity_attr_templates,
	[hwmon_fan] = hwmon_fan_attr_templates,
	[hwmon_pwm] = hwmon_pwm_attr_templates,
	[hwmon_intrusion] = hwmon_intrusion_attr_templates,
};

static const int __templates_size[] = {
	[hwmon_chip] = ARRAY_SIZE(hwmon_chip_attrs),
	[hwmon_temp] = ARRAY_SIZE(hwmon_temp_attr_templates),
	[hwmon_in] = ARRAY_SIZE(hwmon_in_attr_templates),
	[hwmon_curr] = ARRAY_SIZE(hwmon_curr_attr_templates),
	[hwmon_power] = ARRAY_SIZE(hwmon_power_attr_templates),
	[hwmon_energy] = ARRAY_SIZE(hwmon_energy_attr_templates),
	[hwmon_humidity] = ARRAY_SIZE(hwmon_humidity_attr_templates),
	[hwmon_fan] = ARRAY_SIZE(hwmon_fan_attr_templates),
	[hwmon_pwm] = ARRAY_SIZE(hwmon_pwm_attr_templates),
	[hwmon_intrusion] = ARRAY_SIZE(hwmon_intrusion_attr_templates),
};

static int hwmon_num_channel_attrs(const struct hwmon_channel_info *info)
{
	int i, n;

	for (i = n = 0; info->config[i]; i++)
		n += hweight32(info->config[i]);

	return n;
}

static int hwmon_genattrs(const void *drvdata,
			  struct attribute **attrs,
			  const struct hwmon_ops *ops,
			  const struct hwmon_channel_info *info)
{
	const char * const *templates;
	int template_size;
	int i, aindex = 0;

	if (info->type >= ARRAY_SIZE(__templates))
		return -EINVAL;

	templates = __templates[info->type];
	template_size = __templates_size[info->type];

	for (i = 0; info->config[i]; i++) {
		u32 attr_mask = info->config[i];
		u32 attr;

		while (attr_mask) {
			struct attribute *a;

			attr = __ffs(attr_mask);
			attr_mask &= ~BIT(attr);
			if (attr >= template_size)
				return -EINVAL;
			a = hwmon_genattr(drvdata, info->type, attr, i,
					  templates[attr], ops);
			if (IS_ERR(a)) {
				if (PTR_ERR(a) != -ENOENT)
					return PTR_ERR(a);
				continue;
			}
			attrs[aindex++] = a;
		}
	}
	return aindex;
}

static struct attribute **
__hwmon_create_attrs(const void *drvdata, const struct hwmon_chip_info *chip)
{
	int ret, i, aindex = 0, nattrs = 0;
	struct attribute **attrs;

	for (i = 0; chip->info[i]; i++)
		nattrs += hwmon_num_channel_attrs(chip->info[i]);

	if (nattrs == 0)
		return ERR_PTR(-EINVAL);

	attrs = kcalloc(nattrs + 1, sizeof(*attrs), GFP_KERNEL);
	if (!attrs)
		return ERR_PTR(-ENOMEM);

	for (i = 0; chip->info[i]; i++) {
		ret = hwmon_genattrs(drvdata, &attrs[aindex], chip->ops,
				     chip->info[i]);
		if (ret < 0) {
			hwmon_free_attrs(attrs);
			return ERR_PTR(ret);
		}
		aindex += ret;
	}

	return attrs;
}

/* device_add_attrs without sysfs: the class attribute group, then the
 * device's groups; a group's is_visible decides each mode (0: absent). */
static void hwmon_files_remove(struct hwmon_device *hwdev)
{
	struct nv61_hwmon_file *f, *next;

	list_for_each_entry_safe(f, next, &hwmon_files, link)
		if (f->hwdev == hwdev) {
			list_del(&f->link);
			kfree(f);
		}
}

static int hwmon_file_add(struct hwmon_device *hwdev, struct attribute *attr, umode_t mode)
{
	struct nv61_hwmon_file *f;

	if (!mode)
		return 0;
	f = kzalloc(sizeof(*f), GFP_KERNEL);
	if (!f)
		return -ENOMEM;
	f->id = hwmon_next_file++;
	f->hwdev = hwdev;
	f->attr = attr;
	f->mode = mode;
	list_add_tail(&f->link, &hwmon_files);
	return 0;
}

static int hwmon_device_register_files(struct hwmon_device *hwdev)
{
	int g, i, ret;

	ret = hwmon_file_add(hwdev, &dev_attr_name.attr, hwmon_dev_attr_is_visible(hwdev, &dev_attr_name.attr));
	for (g = 0; !ret && hwdev->groups && hwdev->groups[g]; g++) {
		const struct attribute_group *grp = hwdev->groups[g];

		for (i = 0; !ret && grp->attrs && grp->attrs[i]; i++) {
			struct attribute *a = grp->attrs[i];
			umode_t mode = grp->is_visible ? grp->is_visible(&hwdev->dev.kobj, a, i) : a->mode;

			ret = hwmon_file_add(hwdev, a, mode);
		}
	}
	if (ret)
		hwmon_files_remove(hwdev);
	return ret;
}

/* lib/string.c v6.1.100 strpbrk: the layer's string set has no strpbrk. */
static char *hwmon_strpbrk(const char *cs, const char *ct)
{
	const char *sc1, *sc2;

	for (sc1 = cs; *sc1 != '\0'; ++sc1) {
		for (sc2 = ct; *sc2 != '\0'; ++sc2) {
			if (*sc1 == *sc2)
				return (char *)sc1;
		}
	}
	return NULL;
}
#define strpbrk hwmon_strpbrk

static int hwmon_id_alloc(void)
{
	int id;

	for (id = 0; id < HWMON_ID_MAX; id++)
		if (!(hwmon_ids & BIT(id))) {
			hwmon_ids |= BIT(id);
			return id;
		}
	return -ENOSPC;
}

static void hwmon_id_free(int id)
{
	if (id >= 0 && id < HWMON_ID_MAX)
		hwmon_ids &= ~BIT(id);
}

static struct device *
__hwmon_device_register(struct device *dev, const char *name, void *drvdata,
			const struct hwmon_chip_info *chip,
			const struct attribute_group **groups)
{
	struct hwmon_device *hwdev;
	struct device *hdev;
	int i, err, id;

	/* Complain about invalid characters in hwmon name attribute */
	if (name && (!strlen(name) || strpbrk(name, "-* \t\n")))
		dev_warn(dev,
			 "hwmon: '%s' is not a valid name attribute, please fix\n",
			 name);

	id = hwmon_id_alloc();
	if (id < 0)
		return ERR_PTR(id);

	hwdev = kzalloc(sizeof(*hwdev), GFP_KERNEL);
	if (hwdev == NULL) {
		err = -ENOMEM;
		goto ida_remove;
	}

	hdev = &hwdev->dev;

	if (chip) {
		struct attribute **attrs;
		int ngroups = 2; /* terminating NULL plus &hwdev->groups */

		if (groups)
			for (i = 0; groups[i]; i++)
				ngroups++;

		hwdev->groups = kcalloc(ngroups, sizeof(*groups), GFP_KERNEL);
		if (!hwdev->groups) {
			err = -ENOMEM;
			goto free_hwmon;
		}

		attrs = __hwmon_create_attrs(drvdata, chip);
		if (IS_ERR(attrs)) {
			err = PTR_ERR(attrs);
			goto free_hwmon;
		}

		hwdev->group.attrs = attrs;
		ngroups = 0;
		hwdev->groups[ngroups++] = &hwdev->group;

		if (groups) {
			for (i = 0; groups[i]; i++)
				hwdev->groups[ngroups++] = groups[i];
		}
	} else if (groups) {
		/* hdev->groups = groups: the caller's array, kept by reference. */
		int ngroups = 1;

		for (i = 0; groups[i]; i++)
			ngroups++;
		hwdev->groups = kcalloc(ngroups, sizeof(*groups), GFP_KERNEL);
		if (!hwdev->groups) {
			err = -ENOMEM;
			goto free_hwmon;
		}
		for (i = 0; groups[i]; i++)
			hwdev->groups[i] = groups[i];
	}

	hwdev->name = name;
	hdev->parent = dev;
	hwdev->chip = chip;
	hwdev->id = id;
	dev_set_drvdata(hdev, drvdata);
	scnprintf(hdev->name_ciuki, sizeof(hdev->name_ciuki), HWMON_ID_PREFIX "%d", id);
	hdev->kobj.name = hdev->name_ciuki;
	/* device_register: the attribute files appear with the device. */
	err = hwmon_device_register_files(hwdev);
	if (err)
		goto free_hwmon;
	list_add_tail(&hwdev->link, &hwmon_devices);
	hwmon_stats.registered++;
	return hdev;

free_hwmon:
	hwmon_dev_release(hwdev);
ida_remove:
	hwmon_id_free(id);
	hwmon_stats.refused++;
	return ERR_PTR(err);
}

struct device *
hwmon_device_register_with_groups(struct device *dev, const char *name,
				  void *drvdata,
				  const struct attribute_group **groups)
{
	if (!name)
		return ERR_PTR(-EINVAL);

	return __hwmon_device_register(dev, name, drvdata, NULL, groups);
}

struct device *
hwmon_device_register_with_info(struct device *dev, const char *name,
				void *drvdata,
				const struct hwmon_chip_info *chip,
				const struct attribute_group **extra_groups)
{
	if (!dev || !name || !chip)
		return ERR_PTR(-EINVAL);

	if (!chip->ops || !chip->ops->is_visible || !chip->info)
		return ERR_PTR(-EINVAL);

	return __hwmon_device_register(dev, name, drvdata, chip, extra_groups);
}

void hwmon_device_unregister(struct device *dev)
{
	struct hwmon_device *hwdev, *found = NULL;

	if (!dev || IS_ERR(dev))
		return;
	list_for_each_entry(hwdev, &hwmon_devices, link)
		if (&hwdev->dev == dev) {
			found = hwdev;
			break;
		}
	if (!found) {
		/* hwmon.c:968-979: an unknown device is a bad class ID. */
		dev_dbg(dev->parent, "hwmon_device_unregister() failed: bad class ID!\n");
		hwmon_stats.bad_unregisters++;
		return;
	}
	/* device_unregister: the files go first, then the last reference
	 * releases the device (hwmon_dev_release) and the id is freed. */
	hwmon_files_remove(found);
	list_del(&found->link);
	hwmon_id_free(found->id);
	hwmon_dev_release(found);
	hwmon_stats.unregistered++;
}

/* ---- the owner's view (device.c, inside linuxdrm_call) ------------------- */
int ciuki_nv61_hwmon_next(u32 after, struct nv61_attribute *out)
{
	struct nv61_hwmon_file *f;

	if (!out)
		return -EINVAL;
	list_for_each_entry(f, &hwmon_files, link)
		if (f->id > after) {
			struct nv61_attribute copy = {.id = f->id, .mode = f->mode};

			strscpy(copy.device, f->hwdev->dev.name_ciuki, sizeof(copy.device));
			strscpy(copy.name, f->attr->name, sizeof(copy.name));
			*out = copy;
			return 0;
		}
	return -ENOENT;
}

int ciuki_nv61_hwmon_read(u32 id, char *out, u32 bytes)
{
	struct nv61_hwmon_file *f, *found = NULL;
	struct device_attribute *dattr;
	ssize_t ret;
	char *buf;
	u32 n;

	if (!out || !bytes)
		return -EINVAL;
	list_for_each_entry(f, &hwmon_files, link)
		if (f->id == id) {
			found = f;
			break;
		}
	if (!found)
		return -ENOENT;
	dattr = to_dev_attr(found->attr);
	/* sysfs_kf_seq_show: a file without read permission or show has no
	 * read operation (fs/sysfs/file.c, -EIO there; the mode is the gate). */
	if (!(found->mode & 0444) || !dattr->show)
		return -EACCES;
	buf = kzalloc(PAGE_SIZE, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;
	ret = dattr->show(&found->hwdev->dev, dattr, buf);
	hwmon_stats.reads++;
	if (ret < 0) {
		hwmon_stats.read_errors++;
		kfree(buf);
		return (int)ret;
	}
	if (ret > PAGE_SIZE)
		ret = PAGE_SIZE;  /* sysfs_kf_seq_show: a show may not return more than a page */
	n = (u32)ret < bytes - 1 ? (u32)ret : bytes - 1;
	memcpy(out, buf, n);
	out[n] = 0;
	kfree(buf);
	return (int)n;
}

/* After the original removal (nouveau_drm_device_fini ->
 * nouveau_hwmon_fini) nothing may remain: the show callbacks are the
 * module's and their driver data the freed drm_device. A leftover is
 * counted, its files withdrawn and its memory released, so no later read
 * can reach it. */
unsigned ciuki_nv61_hwmon_teardown(void)
{
	unsigned leftover = 0;

	while (!list_empty(&hwmon_devices)) {
		struct hwmon_device *hwdev = list_first_entry(&hwmon_devices, struct hwmon_device, link);

		hwmon_files_remove(hwdev);
		list_del(&hwdev->link);
		hwmon_id_free(hwdev->id);
		hwmon_dev_release(hwdev);
		leftover++;
	}
	hwmon_stats.leftovers += leftover;
	return leftover;
}

void ciuki_nv61_hwmon_stats(struct nv61_hwmon_stats *out)
{
	struct hwmon_device *hwdev;
	struct nv61_hwmon_file *f;

	*out = hwmon_stats;
	out->devices = out->files = 0;
	list_for_each_entry(hwdev, &hwmon_devices, link)
		out->devices++;
	list_for_each_entry(f, &hwmon_files, link)
		out->files++;
}
