/* Host-only observability for the storage gate shims (never in firmware). */
#ifndef STORAGE_HOST_TEST_H
#define STORAGE_HOST_TEST_H

#include <stdbool.h>

void storage_host_set_mounted(bool mounted);
bool storage_host_is_mounted(void);
void storage_host_reset_counters(void);
int storage_host_sessions(void);
int storage_host_replaces(void);
int storage_host_free_checks(void);

#endif /* STORAGE_HOST_TEST_H */
