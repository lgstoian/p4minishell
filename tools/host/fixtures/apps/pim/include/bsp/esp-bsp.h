/* Standalone host stand-in for the board mount point (host gate only).
 * The generated pim_host_paths.h points it at a per-run temp SD directory. */
#ifndef PIM_HOST_BSP_H
#define PIM_HOST_BSP_H

#include "pim_host_paths.h"

#define BSP_SD_MOUNT_POINT PIM_HOST_SD_ROOT

#endif /* PIM_HOST_BSP_H */
