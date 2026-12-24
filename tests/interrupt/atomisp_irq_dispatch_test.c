// SPDX-License-Identifier: GPL-2.0-only
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/module.h>

static irqreturn_t atomisp_test_handler(int irq, void *data)
{
	unsigned int *calls = data;

	(*calls)++;
	return IRQ_HANDLED;
}

static int __init atomisp_irq_dispatch_test_init(void)
{
	unsigned int calls = 0;
	int irq;
	int ret;

	/* Use a dedicated software descriptor, never the graphics IRQ. */
	irq = irq_alloc_desc(0);
	if (irq < 0)
		return irq;

	irq_set_chip_and_handler(irq, &dummy_irq_chip, handle_simple_irq);
	irq_clear_status_flags(irq, IRQ_NOREQUEST);
	ret = request_irq(irq, atomisp_test_handler, 0,
			  "atomisp-dispatch-test", &calls);
	if (ret)
		goto free_descriptor;

	ret = generic_handle_irq_safe(irq);
	free_irq(irq, &calls);
	if (!ret && calls != 1)
		ret = -EIO;
	if (!ret)
		pr_info("atomisp_irq_dispatch_test: synthetic interrupt delivered exactly once\n");

free_descriptor:
	irq_free_desc(irq);
	return ret;
}

static void __exit atomisp_irq_dispatch_test_exit(void)
{
}

module_init(atomisp_irq_dispatch_test_init);
module_exit(atomisp_irq_dispatch_test_exit);

MODULE_DESCRIPTION("Isolated software interrupt dispatch test for an AtomISP bridge");
MODULE_LICENSE("GPL");
