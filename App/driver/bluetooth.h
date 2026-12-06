/* Copyright 2026 Armel F4HWN
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 */

#ifndef DRIVER_BLUETOOTH_H
#define DRIVER_BLUETOOTH_H

#include <stdbool.h>
#include <stdint.h>

void BT_Init(void);
bool BT_IsEnabled(void);
void BT_SetEnabled(bool enabled);

bool BT_K5ViewerPing(void);
// burstStart: first frame after an ACK or a timeout, the expected ACK
// restarts from this frame; otherwise the frame joins the current burst.
void BT_FrameBegin(uint16_t size, bool burstStart);
void BT_FrameWrite(const void *buffer, uint16_t size);
bool BT_FrameEnd(void);

// Flow control, once per answer of UV Studio to the burst sent: 1 when it
// acknowledged every frame, -1 when its ACK is wrong (it missed a frame of
// the burst), 0 when no answer came yet.
int8_t BT_TakeFrameAck(void);
// Like the stock firmware, a frame is only sent as a reply: true when a
// message arrived since the previous frame, 90 to 190 ms ago.
bool BT_ReplyAllowed(uint32_t now10ms);

// True when nothing (no ACK, keepalive or key) arrived since the last frame
// sent: inside a burst, the go-ahead for its next frame; when the link is
// lost, the signature of a PHY6235 whose GATT server wedged.
bool BT_LastFrameUnanswered(void);
// Power-cycle the PHY6235 without blocking (300 ms off, 200 ms boot); it
// drops any BLE connection and advertises again.
void BT_RestartModule(void);

#endif
