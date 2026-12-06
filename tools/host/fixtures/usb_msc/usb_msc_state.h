/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * @brief GATE-ONLY MSC slot state model for tools/host_usb_gate.py.
 *
 * This is test scaffolding under tools/host/, never compiled into firmware.
 * It mirrors the connect/disconnect decisions in the shipped
 * components/usb/usb.c event handler so they can be exercised without a board.
 * Static guards in the gate reject the tree if the shipped transitions drift
 * away from this model. Physical attach is never simulated as a PASS.
 */
#ifndef USB_MSC_GATE_STATE_H
#define USB_MSC_GATE_STATE_H

#include <stdbool.h>
#include <stddef.h>

#define USB_MSC_MODEL_MAX_SLOTS 8

typedef enum {
    USB_MSC_SLOT_FREE = 0,
    USB_MSC_SLOT_CONNECTING,
    USB_MSC_SLOT_CONNECTED,
    USB_MSC_SLOT_MOUNTED,
} usb_msc_slot_state_t;

typedef struct {
    usb_msc_slot_state_t state[USB_MSC_MODEL_MAX_SLOTS];
    const void *device[USB_MSC_MODEL_MAX_SLOTS];
    int count;
    int refused;
} usb_msc_model_t;

void usb_msc_model_init(usb_msc_model_t *model, int count);
bool usb_msc_model_slot_valid(const usb_msc_model_t *model, int slot);
usb_msc_slot_state_t usb_msc_model_state_at(const usb_msc_model_t *model, int slot);
const void *usb_msc_model_device_at(const usb_msc_model_t *model, int slot);
int usb_msc_model_refused(const usb_msc_model_t *model);

/** First free slot -> CONNECTING. False when every slot is busy
 *  (the shipped handler's "all N slots busy" refusal). */
bool usb_msc_model_claim(usb_msc_model_t *model, int *slot_out);
/** Unplug while enumerating: CONNECTING -> FREE, result dropped. */
bool usb_msc_model_abort(usb_msc_model_t *model, int slot);
/** Enumeration finished: CONNECTING -> CONNECTED (ok) or FREE (failure). */
bool usb_msc_model_enum_done(usb_msc_model_t *model, int slot, bool ok,
                             const void *device);
/** Mount / unmount a connected slot. */
bool usb_msc_model_mount(usb_msc_model_t *model, int slot);
bool usb_msc_model_unmount(usb_msc_model_t *model, int slot);
/** Disconnect by device handle: any state -> FREE. Returns slot or -1. */
int usb_msc_model_disconnect(usb_msc_model_t *model, const void *device);
/** Number of connected or mounted slots. */
int usb_msc_model_connected_count(const usb_msc_model_t *model);

#endif
