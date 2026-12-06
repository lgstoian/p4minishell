/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * @brief GATE-ONLY MSC state model implementation (see usb_msc_state.h).
 */
#include "usb_msc_state.h"

#include <string.h>

void usb_msc_model_init(usb_msc_model_t *model, int count)
{
    memset(model, 0, sizeof(*model));
    if (count < 0 || count > USB_MSC_MODEL_MAX_SLOTS) {
        count = 0;
    }
    model->count = count;
}

bool usb_msc_model_slot_valid(const usb_msc_model_t *model, int slot)
{
    return model != NULL && slot >= 0 && slot < model->count;
}

usb_msc_slot_state_t usb_msc_model_state_at(const usb_msc_model_t *model, int slot)
{
    if (!usb_msc_model_slot_valid(model, slot)) {
        return USB_MSC_SLOT_FREE;
    }
    return model->state[slot];
}

const void *usb_msc_model_device_at(const usb_msc_model_t *model, int slot)
{
    if (!usb_msc_model_slot_valid(model, slot)) {
        return NULL;
    }
    return model->device[slot];
}

int usb_msc_model_refused(const usb_msc_model_t *model)
{
    return model != NULL ? model->refused : 0;
}

bool usb_msc_model_claim(usb_msc_model_t *model, int *slot_out)
{
    int slot;

    if (model == NULL || slot_out == NULL) {
        return false;
    }
    *slot_out = -1;
    for (slot = 0; slot < model->count; slot++) {
        if (model->state[slot] == USB_MSC_SLOT_FREE &&
            model->device[slot] == NULL) {
            break;
        }
    }
    /* CANARY MARKER: removing this bound simulates a fake successful attach
     * on a full bus; tools/host_usb_gate.py --self-test must go red. */
    if (slot < 0 || slot >= model->count) {
        model->refused++;
        return false;
    }
    model->state[slot] = USB_MSC_SLOT_CONNECTING;
    *slot_out = slot;
    return true;
}

bool usb_msc_model_abort(usb_msc_model_t *model, int slot)
{
    if (!usb_msc_model_slot_valid(model, slot) ||
        model->state[slot] != USB_MSC_SLOT_CONNECTING) {
        return false;
    }
    model->state[slot] = USB_MSC_SLOT_FREE;
    model->device[slot] = NULL;
    return true;
}

bool usb_msc_model_enum_done(usb_msc_model_t *model, int slot, bool ok,
                             const void *device)
{
    if (!usb_msc_model_slot_valid(model, slot) ||
        model->state[slot] != USB_MSC_SLOT_CONNECTING) {
        return false;
    }
    if (!ok || device == NULL) {
        model->state[slot] = USB_MSC_SLOT_FREE;
        model->device[slot] = NULL;
        return false;
    }
    model->device[slot] = device;
    model->state[slot] = USB_MSC_SLOT_CONNECTED;
    return true;
}

bool usb_msc_model_mount(usb_msc_model_t *model, int slot)
{
    if (!usb_msc_model_slot_valid(model, slot) ||
        model->state[slot] != USB_MSC_SLOT_CONNECTED) {
        return false;
    }
    model->state[slot] = USB_MSC_SLOT_MOUNTED;
    return true;
}

bool usb_msc_model_unmount(usb_msc_model_t *model, int slot)
{
    if (!usb_msc_model_slot_valid(model, slot) ||
        model->state[slot] != USB_MSC_SLOT_MOUNTED) {
        return false;
    }
    model->state[slot] = USB_MSC_SLOT_CONNECTED;
    return true;
}

int usb_msc_model_disconnect(usb_msc_model_t *model, const void *device)
{
    int slot;

    if (model == NULL || device == NULL) {
        return -1;
    }
    for (slot = 0; slot < model->count; slot++) {
        if (model->device[slot] == device) {
            model->state[slot] = USB_MSC_SLOT_FREE;
            model->device[slot] = NULL;
            return slot;
        }
    }
    return -1;
}

int usb_msc_model_connected_count(const usb_msc_model_t *model)
{
    int count = 0;
    int slot;

    if (model == NULL) {
        return 0;
    }
    for (slot = 0; slot < model->count; slot++) {
        if (model->state[slot] == USB_MSC_SLOT_CONNECTED ||
            model->state[slot] == USB_MSC_SLOT_MOUNTED) {
            count++;
        }
    }
    return count;
}
