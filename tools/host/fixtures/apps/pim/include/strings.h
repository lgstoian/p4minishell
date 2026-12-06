/* Standalone host stand-in for the BSD strcasestr declaration (host gate).
 * The implementation lives in pim_host_stubs.c. */
#ifndef PIM_HOST_STRINGS_H
#define PIM_HOST_STRINGS_H

char *strcasestr(const char *haystack, const char *needle);

#endif /* PIM_HOST_STRINGS_H */
