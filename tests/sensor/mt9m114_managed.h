/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ATOMISP_MT9M114_MANAGED_H
#define ATOMISP_MT9M114_MANAGED_H

#include <linux/types.h>

int mt9m114_managed_check(bool hd);
int mt9m114_managed_start(bool hd);
int mt9m114_managed_stop(void);

#endif
