// SPDX-License-Identifier: GPL-2.0-only
/*
 * Runtime bring-up for the SM8750 Iris video codec node.
 *
 * The y900 DTS keeps video-codec@aa00000 disabled and the kernel was built
 * without CONFIG_OF_CONFIGFS, so userspace cannot apply an overlay.  Apply a
 * tiny overlay here, then create the platform device by hand: an overlay
 * property update does not run of_platform_populate() for an already existing
 * node.
 */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>

#include "iris-overlay.dtbo.h"

static int ovcs_id;
static struct platform_device *iris_pdev;
static struct device_node *iris_np;

static int __init mojito_iris_overlay_init(void)
{
	struct device_node *np;
	int ret;

	ret = of_overlay_fdt_apply(iris_overlay_dtbo, iris_overlay_dtbo_len,
				   &ovcs_id, NULL);
	if (ret) {
		pr_err("mojito-iris: overlay apply failed: %d\n", ret);
		return ret;
	}

	np = of_find_node_by_path("/soc@0/video-codec@aa00000");
	if (!np) {
		pr_err("mojito-iris: video node not found\n");
		of_overlay_remove(&ovcs_id);
		return -ENODEV;
	}
	if (!of_device_is_available(np)) {
		pr_err("mojito-iris: video node still unavailable\n");
		of_node_put(np);
		of_overlay_remove(&ovcs_id);
		return -ENODEV;
	}

	/*
	 * Applying the overlay already populates the newly available node
	 * (OF_POPULATED is set and the IOMMU group is joined).  Reusing that
	 * device is required: of_platform_device_create() returns NULL for an
	 * already populated node.
	 */
	iris_pdev = of_find_device_by_node(np);
	if (!iris_pdev) {
		pr_info("mojito-iris: overlay did not populate, creating device\n");
		/* A previous unload can leave the flag set without a device. */
		of_node_clear_flag(np, OF_POPULATED);
		iris_pdev = of_platform_device_create(np, NULL, NULL);
	}
	iris_np = of_node_get(np);
	of_node_put(np);
	if (!iris_pdev) {
		pr_err("mojito-iris: no platform device after overlay\n");
		of_overlay_remove(&ovcs_id);
		return -ENODEV;
	}

	pr_info("mojito-iris: overlay applied, platform device %s ready\n",
		iris_pdev->name);
	return 0;
}

static void __exit mojito_iris_overlay_exit(void)
{
	if (iris_pdev)
		platform_device_unregister(iris_pdev);
	if (iris_np) {
		of_node_clear_flag(iris_np, OF_POPULATED);
		of_node_put(iris_np);
	}
	if (ovcs_id)
		of_overlay_remove(&ovcs_id);
	pr_info("mojito-iris: overlay removed\n");
}

module_init(mojito_iris_overlay_init);
module_exit(mojito_iris_overlay_exit);

MODULE_DESCRIPTION("Runtime DT overlay for the SM8750 Iris video codec");
MODULE_LICENSE("GPL");
