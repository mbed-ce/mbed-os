/* mbed Microcontroller Library
 * Copyright (c) 2026 ARM Limited, All rights reserved.
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed under the Apache License, Version 2.0 (the "License"); you may
 * not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef USBPHYHW_RA8M1_H
#define USBPHYHW_RA8M1_H

#if defined(DEVICE_USBDEVICE) && DEVICE_USBDEVICE

#include "USBPhy.h"

/**
 * \brief USB Phy driver for the Renesas RA8M1 USBHS (USB 2.0 High-Speed)
 * peripheral controller, as fitted to the EK-RA8M1 (connector J31).
 *
 * The USBHS peripheral is a pipe based USB device controller:
 *  - Pipe 0 is the default control pipe (DCP), 64 byte buffer
 *  - Pipes 1 and 2 can be used for bulk or isochronous transfers
 *  - Pipes 3 to 5 can be used for bulk transfers
 *  - Pipes 6 to 9 can only be used for interrupt transfers and have
 *    fixed 64 byte buffers
 *  - The FIFO buffer RAM shared by pipes 1 to 5 (8.5 KB in 64 byte blocks)
 *    is allocated through the PIPEBUF register when an endpoint is added.
 *  - The peripheral handles SETUP/STATUS staging of control transfers in
 *    hardware, the driver feeds the data stages through the CFIFO.
 *
 * This driver assigns pipes dynamically when endpoints are added by the
 * USBDevice stack (see USBPhyHw::endpoint_add).
 */

/* Bus speed the device attaches with:
 * 1: USB 2.0 high speed (480 Mbit/s). The PHY negotiates high-speed operation
 *    during the bus reset. SOF interrupts then arrive every 125 us
 *    (microframe) instead of every 1 ms. If the host does not start
 *    high-speed communication after the reset handshake, the device attaches
 *    again as a full-speed device.
 * 0: full speed (12 Mbit/s) although the high-speed PHY is used. This matches
 *    the timing model of the mbed USB stack (1 ms frames) and is the setting
 *    to use for isochronous (audio) class devices. */
#ifndef USBPHY_RA8M1_HIGH_SPEED
#define USBPHY_RA8M1_HIGH_SPEED   1
#endif

class USBPhyHw : public USBPhy {
public:
    USBPhyHw();
    virtual ~USBPhyHw();

    virtual void init(USBPhyEvents *events);
    virtual void deinit();
    virtual bool powered();
    virtual void connect();
    virtual void disconnect();
    virtual void configure();
    virtual void unconfigure();
    virtual void sof_enable();
    virtual void sof_disable();
    virtual void set_address(uint8_t address);
    virtual void remote_wakeup();
    virtual const usb_ep_table_t *endpoint_table();

    virtual uint32_t ep0_set_max_packet(uint32_t max_packet);
    virtual void ep0_setup_read_result(uint8_t *buffer, uint32_t size);
    virtual void ep0_read(uint8_t *data, uint32_t size);
    virtual uint32_t ep0_read_result();
    virtual void ep0_write(uint8_t *buffer, uint32_t size);
    virtual void ep0_stall();

    virtual bool endpoint_add(usb_ep_t endpoint, uint32_t max_packet, usb_ep_type_t type);
    virtual void endpoint_remove(usb_ep_t endpoint);
    virtual void endpoint_stall(usb_ep_t endpoint);
    virtual void endpoint_unstall(usb_ep_t endpoint);

    virtual bool endpoint_read(usb_ep_t endpoint, uint8_t *data, uint32_t size);
    virtual uint32_t endpoint_read_result(usb_ep_t endpoint);
    virtual bool endpoint_write(usb_ep_t endpoint, uint8_t *data, uint32_t size);
    virtual void endpoint_abort(usb_ep_t endpoint);

    virtual void process();

    /* Called from the USBHS interrupt service routine */
    static void _usbisr(void);

private:
    /* Number of pipes including the default control pipe */
#define PIPE_NUM      (10)
#define USB_MIN_PIPE_NO (1u)

    /* Pipe classes of the USBHS module */
#define PIPE_ISO_LAST    (2u)   /* pipes 1..2: bulk or isochronous */
#define PIPE_BULK_LAST   (5u)   /* pipes 1..5: bulk */
#define PIPE_INT_FIRST   (6u)   /* pipes 6..9: interrupt only, 64 byte buffers */
#define PIPE_INT_LAST    (9u)

    /* FIFO buffer RAM of pipes 1 to 5: 136 blocks of 64 bytes, blocks 0-3 are
     * reserved for the DCP and 4-7 for pipes 6 to 9. */
#define FIFO_BLOCK_FIRST  (8u)
#define FIFO_BLOCK_COUNT  (128u)
#define FIFO_BLOCK_MAX    (32u)  /* 2 KB per pipe */

    typedef struct {
        bool        enable;
        uint16_t    status;
        uint32_t    req_size;
        uint32_t    data_cnt;
        uint8_t     *p_data;
    } pipe_ctrl_t;

    USBPhyEvents *events;
    pipe_ctrl_t pipe_ctrl[PIPE_NUM];
    /* Endpoint (including direction bit) assigned to each pipe */
    usb_ep_t pipe2ep[PIPE_NUM];
    uint16_t setup_buffer[4];
    bool attach_pending;
    bool connected;
    bool sof_enabled;
    /* High-speed operation is currently enabled (turned off by the
     * full-speed fallback) */
    bool high_speed;
    /* Bus traffic was seen since the last reset */
    volatile bool link_seen;
    /* FIFO buffer blocks allocated to pipes 1 to 5 */
    uint8_t  pipe_buf_first[PIPE_NUM];
    uint8_t  pipe_buf_blocks[PIPE_NUM];
    uint32_t fifo_block_mask;

    void chg_curpipe(uint16_t pipe, uint16_t isel);
    uint16_t is_set_frdy(uint16_t pipe, uint16_t isel);
    uint8_t *read_fifo(uint16_t pipe, uint16_t count, uint8_t *read_p);
    uint16_t read_data(uint16_t pipe);
    void fifo_to_buf(uint16_t pipe);
    void set_mbw(uint16_t mbw);
    uint8_t *write_fifo(uint16_t pipe, uint16_t count, uint8_t *write_p);
    uint16_t write_data(uint16_t pipe);
    void buf_to_fifo(uint16_t pipe);
    volatile uint16_t *get_pipectr_reg(uint16_t pipe);
    volatile uint16_t *get_pipetre_reg(uint16_t pipe);
    volatile uint16_t *get_pipetrn_reg(uint16_t pipe);
    uint16_t get_pid(uint16_t pipe);
    void set_pid(uint16_t pipe, uint16_t new_pid);
    void cpu_delay_1us(uint32_t time);
    void clear_pipe(uint16_t pipe);
    bool alloc_pipe_buffer(uint16_t pipe, uint32_t max_packet);
    void free_pipe_buffer(uint16_t pipe);
    void attach();
    void fall_back_to_full_speed();
    uint16_t EP2PIPE(usb_ep_t endpoint);
    usb_ep_t PIPE2EP(uint16_t pipe);
    void ctrl_end(uint16_t status);
    void data_end(uint16_t pipe, uint16_t status);
    void forced_termination(uint16_t pipe, uint16_t status);
};

#endif /* DEVICE_USBDEVICE */

#endif
