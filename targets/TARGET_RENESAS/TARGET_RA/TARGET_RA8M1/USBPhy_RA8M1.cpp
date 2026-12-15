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

/* USB device (peripheral) driver for the Renesas RA8M1 USBHS module
 * (R_USB_HS0), as used on the USB high-speed connector (J31) of the EK-RA8M1.
 *
 * Derived from the register level USBPhy implementation of the RA4M1
 * (targets/TARGET_RENESAS/TARGET_RA/TARGET_RA4M1) which drives the full-speed
 * sibling of the same Renesas pipe based USB 2.0 IP. The differences of the
 * USBHS module taken care of here are:
 *  - USBHS at 0x40351000, module stop bit MSTPB12, single combined
 *    USBHS_USB_INT_RESUME interrupt.
 *  - The PHY is a UTMI+ high-speed PHY with an internal PLL that is clocked
 *    from the main oscillator (PHYSET.CLKSEL).
 *  - 32-bit CPU interface to the FIFO ports. Packets are written with 32-bit
 *    accesses, the trailing 1 or 2 bytes through the upper half of the port
 *    with a reduced access width.
 *  - Pipes 1 and 2: bulk or isochronous, pipes 3 to 5: bulk, pipes 6 to 9:
 *    interrupt only (fixed 64 byte buffers). The FIFO buffer RAM of pipes 1
 *    to 5 is allocated through the PIPEBUF register.
 *  - Remote wakeup uses DVSTCTR0.WKUP.
 *
 * Reference: RA8M1 Group User's Manual: Hardware (R01UH0994EJ), chapter
 * "USB 2.0 High-Speed Module (USBHS)" and the FSP r_usb_basic driver in
 * ra/fsp/src/r_usb_basic.
 */

#if defined(DEVICE_USBDEVICE) && DEVICE_USBDEVICE

/* The FSP headers carry their own extern "C" guards (FSP_HEADER/FSP_FOOTER)
 * and pull in C++ library headers, so they must not be wrapped here. */
#include "bsp_api.h"
#include "r_ioport.h"
#include "vector_data.h"

#include "PinNames.h"
#include "PinNamesTypes.h"
#include "pinmap.h"

#include "USBPhyHw.h"
#include <string.h>

/* ---------------------------------------------------------------------------
 * Register bit definitions (USBHS)
 * ------------------------------------------------------------------------- */

/* System Configuration Control Register */
#define USB_CNEN                (0x0100u)   /* b8: Single end receiver enable */
#define USB_HSE                 (0x0080u)   /* b7: High-speed operation enable */
#define USB_DCFM                (0x0040u)   /* b6: Controller function select */
#define USB_DRPD                (0x0020u)   /* b5: D+/D- pull down control */
#define USB_DPRPU               (0x0010u)   /* b4: D+ pull up control */
#define USB_USBE                (0x0001u)   /* b0: USB module enable */

/* CPU Bus Wait Register: an access takes BWAIT + 2 cycles */
#define USB_BWAIT_7             (0x0007u)

/* CFIFO Port Select Register */
#define USB_RCNT                (0x8000u)   /* b15: Read count mode */
#define USB_MBW                 (0x0C00u)   /* b11-10: FIFO access bit width */
#define USB_MBW_32              (0x0800u)   /* FIFO access : 32bit */
#define USB_MBW_16              (0x0400u)   /* FIFO access : 16bit */
#define USB_MBW_8               (0x0000u)   /* FIFO access : 8bit */
#define USB_ISEL                (0x0020u)   /* b5: DCP FIFO port direction select */
#define USB_ISEL_WRITE          (0x0020u)   /* write */
#define USB_ISEL_READ           (0x0000u)   /* read */
#define USB_CURPIPE             (0x000Fu)   /* b3-0: PIPE select */

/* Access width of the FIFO ports (all reads and writes of 4 byte groups) */
#define USB_FIFO_MBW            USB_MBW_32

/* CFIFO Port Control Register */
#define USB_BVAL                (0x8000u)   /* b15: Buffer valid flag */
#define USB_BCLR                (0x4000u)   /* b14: Buffer clear */
#define USB_FRDY                (0x2000u)   /* b13: FIFO ready */
#define USB_DTLN                (0x0FFFu)   /* b11-0: FIFO data length */

/* Interrupt Enable Register 0 */
#define USB_VBSE                (0x8000u)   /* b15: VBUS interrupt */
#define USB_RSME                (0x4000u)   /* b14: Resume interrupt */
#define USB_SOFE                (0x2000u)   /* b13: Frame update interrupt */
#define USB_DVSE                (0x1000u)   /* b12: Device state transition interrupt */
#define USB_CTRE                (0x0800u)   /* b11: Control transfer stage transition interrupt */
#define USB_BEMPE               (0x0400u)   /* b10: Buffer empty interrupt */
#define USB_NRDYE               (0x0200u)   /* b9: Buffer not ready interrupt */
#define USB_BRDYE               (0x0100u)   /* b8: Buffer ready interrupt */

/* Device State Control Register */
#define USB_WKUP                (0x0100u)   /* b8: Remote wakeup output (device controller) */

/* Interrupt Status Register 0 */
#define USB_VBINT               (0x8000u)   /* b15: VBUS interrupt */
#define USB_RESM                (0x4000u)   /* b14: Resume interrupt */
#define USB_SOFR                (0x2000u)   /* b13: SOF update interrupt */
#define USB_DVST                (0x1000u)   /* b12: Device state transition interrupt */
#define USB_CTRT                (0x0800u)   /* b11: Control transfer stage transition interrupt */
#define USB_BEMP                (0x0400u)   /* b10: Buffer empty interrupt */
#define USB_NRDY                (0x0200u)   /* b9: Buffer not ready interrupt */
#define USB_BRDY                (0x0100u)   /* b8: Buffer ready interrupt */
#define USB_VBSTS               (0x0080u)   /* b7: VBUS input port */
#define USB_DVSQ                (0x0070u)   /* b6-4: Device state */
#define USB_DS_SPD_CNFG         (0x0070u)   /* Suspend Configured */
#define USB_DS_SPD_ADDR         (0x0060u)   /* Suspend Address */
#define USB_DS_SPD_DFLT         (0x0050u)   /* Suspend Default */
#define USB_DS_SPD_POWR         (0x0040u)   /* Suspend Powered */
#define USB_DS_CNFG             (0x0030u)   /* Configured */
#define USB_DS_ADDS             (0x0020u)   /* Address */
#define USB_DS_DFLT             (0x0010u)   /* Default */
#define USB_DS_POWR             (0x0000u)   /* Powered */
#define USB_VALID               (0x0008u)   /* b3: Setup packet detect flag */
#define USB_CTSQ                (0x0007u)   /* b2-0: Control transfer stage */
#define USB_CS_SQER             (0x0006u)   /* Sequence error */
#define USB_CS_WRND             (0x0005u)   /* Ctrl write nodata status stage */
#define USB_CS_WRSS             (0x0004u)   /* Ctrl write status stage */
#define USB_CS_WRDS             (0x0003u)   /* Ctrl write data stage */
#define USB_CS_RDSS             (0x0002u)   /* Ctrl read status stage */
#define USB_CS_RDDS             (0x0001u)   /* Ctrl read data stage */
#define USB_CS_IDST             (0x0000u)   /* Idle or setup stage */

/* PHY Setting Register */
#define USB_REPSEL              (0x0300u)   /* b9-8: Terminating resistance adjustment cycle */
#define USB_REPSEL_16           (0x0100u)   /* 16 s */
#define USB_CLKSEL              (0x0030u)   /* b5-4: PLL input clock frequency */
#define USB_CLKSEL_12           (0x0000u)   /* 12 MHz */
#define USB_CLKSEL_48           (0x0010u)   /* 48 MHz */
#define USB_CLKSEL_20           (0x0020u)   /* 20 MHz */
#define USB_CLKSEL_24           (0x0030u)   /* 24 MHz */
#define USB_PLLRESET            (0x0002u)   /* b1: PLL reset control */
#define USB_DIRPD               (0x0001u)   /* b0: Power down control */

/* PLL Status Register */
#define USB_PLLLOCK             (0x0001u)   /* b0: PLL lock flag */

/* Low Power Status Register */
#define USB_SUSPENDM            (0x4000u)   /* b14: UTMI SuspendM control */

/* USB IO Register Reserved bit masks */
#define BRDYSTS_MASK            (0x03FFu)
#define NRDYSTS_MASK            (0x03FFu)
#define BEMPSTS_MASK            (0x03FFu)

/* Pipe Configuration Register */
#define USB_TYPFIELD            (0xC000u)   /* b15-14: Transfer type */
#define USB_TYPFIELD_ISO        (0xC000u)   /* Isochronous */
#define USB_TYPFIELD_INT        (0x8000u)   /* Interrupt */
#define USB_TYPFIELD_BULK       (0x4000u)   /* Bulk */
#define USB_BFREOFF             (0x0000u)   /* b10: BRDY interrupt mode off */
#define USB_CFG_DBLBOFF         (0x0000u)   /* b9: double buffer off */
#define USB_CFG_CNTMDOFF        (0x0000u)   /* b8: continuous transfer mode off */
#define USB_DIRFIELD            (0x0010u)   /* b4: Transfer direction select */
#define USB_DIR_P_IN            (0x0010u)   /* PERI IN (buffer -> FIFO) */
#define USB_DIR_P_OUT           (0x0000u)   /* PERI OUT (FIFO -> buffer) */
#define USB_EPNUMFIELD          (0x000Fu)   /* b3-0: Endpoint number select */

/* Pipe Maximum Packet Size Register */
#define USB_MXPS                (0x07FFu)   /* b10-0: Maxpacket size */

/* Pipe Buffer Register */
#define USB_PBUF_BUFNMB         (0x00FFu)   /* b7-0: first FIFO buffer block */
#define USB_PBUF_BUFSIZE_POS    (10u)       /* b14-10: number of blocks - 1 */

/* DCP/Pipe Control Register */
#define USB_BSTS                (0x8000u)   /* b15: Buffer status */
#define USB_INBUFM              (0x4000u)   /* b14: IN buffer monitor (PIPE1-5) */
#define USB_CSCLR               (0x2000u)   /* b13: CSSTS clear (PIPE1-9) */
#define USB_ACLRM               (0x0200u)   /* b9: buffer auto clear mode */
#define USB_SQCLR               (0x0100u)   /* b8: Sequence bit clear */
#define USB_SQSET               (0x0080u)   /* b7: Sequence bit set */
#define USB_PBUSY               (0x0020u)   /* b5: pipe busy */
#define USB_CCPL                (0x0004u)   /* b2: Enable control transfer complete */
#define USB_PID                 (0x0003u)   /* b1-0: Response PID */
#define USB_PID_STALL2          (0x0003u)   /* STALL2 */
#define USB_PID_STALL           (0x0002u)   /* STALL */
#define USB_PID_BUF             (0x0001u)   /* BUF */
#define USB_PID_NAK             (0x0000u)   /* NAK */

/* DCP Maximum Packet Size Register */
#define USB_MAXP                (0x007Fu)   /* b6-0: Maxpacket size of DCP */

/* Pipe Transaction Counter Register */
#define USB_TRENB               (0x0200u)   /* b9: Transaction count enable */
#define USB_TRCLR               (0x0100u)   /* b8: Transaction count clear */

/* FIFO read / write result */
#define USB_FIFOERROR           (0x00ffu)   /* FIFO not ready */
#define USB_WRITEEND            (0x0000u)   /* End of write */
#define USB_WRITESHRT           (0x0001u)   /* End of write (short packet) */
#define USB_WRITING             (0x0002u)   /* Write continues */
#define USB_READEND             (0x0000u)   /* End of read */
#define USB_READSHRT            (0x0001u)   /* End of read (short packet) */
#define USB_READING             (0x0002u)   /* Read continues */
#define USB_READOVER            (0x0003u)   /* Buffer size over */

/* Transfer status */
#define USB_DATA_NONE           (1u)
#define USB_DATA_OK             (3u)
#define USB_DATA_SHT            (4u)
#define USB_DATA_OVR            (5u)
#define USB_DATA_STALL          (6u)
#define USB_DATA_ERR            (7u)
#define USB_DATA_READING        (19u)
#define USB_DATA_WRITING        (20u)

/* Pipe numbers */
#define USB_PIPE0               (0x0u)

#define USB_BITSET(x)           ((uint16_t)((uint16_t)1 << (x)))

/* Endpoint 0 maximum packet size (full- and high-speed) */
#define MAX_PACKET_SIZE_EP0     (64u)

/* Frequency of the main oscillator feeding the PHY PLL */
#if (BSP_CFG_XTAL_HZ == 12000000u)
#define USB_PHY_CLKSEL          USB_CLKSEL_12
#elif (BSP_CFG_XTAL_HZ == 20000000u)
#define USB_PHY_CLKSEL          USB_CLKSEL_20
#elif (BSP_CFG_XTAL_HZ == 24000000u)
#define USB_PHY_CLKSEL          USB_CLKSEL_24
#elif (BSP_CFG_XTAL_HZ == 48000000u)
#define USB_PHY_CLKSEL          USB_CLKSEL_48
#else
#error "The USBHS PHY PLL requires a 12, 20, 24 or 48 MHz main oscillator"
#endif

/* USB interrupt priority */
#define USB_IRQ_PRIORITY        (5u)

/* Disconnect time seen by the host before the device attaches again */
#define USB_REATTACH_DELAY_US   (20 * 1000u)

/* ---------------------------------------------------------------------------
 * Driver state
 * ------------------------------------------------------------------------- */

#define USB_MX  R_USB_HS0

static USBPhyHw *instance;
static bool run_later_ctrl_comp = false;

/* Interrupt event counters for debugging, enabled with USBPHY_RA8M1_DEBUG.
 *  0 ISR calls          1 RESM            2 VBINT           3 SOFR
 *  4 DVST               5 PIPE0 BRDY      6 PIPE0 BEMP      7 CTRT
 *  8 PIPEx BRDY         9 PIPEx BEMP     10 PIPEx NRDY     11 last INTSTS0
 * 12 INTSTS0 at CTRT   13 DCPCTR at CTRT 14 last USBREQ    15 control errors
 * 16 PIPE0 NRDY       17 unhandled      18 no event       19 full-speed fallbacks */
#ifdef USBPHY_RA8M1_DEBUG
volatile uint32_t usbphy_dbg[32];
#define USB_DBG_INC(i)     (usbphy_dbg[(i)]++)
#define USB_DBG_SET(i, v)  (usbphy_dbg[(i)] = (uint32_t)(v))
#else
#define USB_DBG_INC(i)     do {} while (0)
#define USB_DBG_SET(i, v)  do {} while (0)
#endif

/* ---------------------------------------------------------------------------
 * Interrupt handler (called from the FSP vector table)
 * ------------------------------------------------------------------------- */
extern "C" void usbhs_int_isr(void)
{
    IRQn_Type irq = R_FSP_CurrentIrqGet();
    R_BSP_IrqStatusClear(irq);

    USB_DBG_INC(0);

    USBPhyHw::_usbisr();
}

/* Global instance, avoids __cxa_guard deadlock in function-local statics */
static USBPhyHw g_usbphy_instance;

USBPhy *get_usb_phy()
{
    return &g_usbphy_instance;
}

USBPhyHw::USBPhyHw() : events(NULL)
{
    for (int i = 0; i < PIPE_NUM; i++) {
        pipe_ctrl[i].enable = false;
        pipe_ctrl[i].status = USB_DATA_NONE;
        pipe_ctrl[i].req_size = 0;
        pipe_ctrl[i].data_cnt = 0;
        pipe_ctrl[i].p_data = NULL;
        pipe2ep[i] = 0;
        pipe_buf_first[i] = 0;
        pipe_buf_blocks[i] = 0;
    }
    attach_pending = false;
    connected = false;
    sof_enabled = false;
    high_speed = false;
    link_seen = false;
    fifo_block_mask = 0;
}

USBPhyHw::~USBPhyHw()
{
}

void USBPhyHw::init(USBPhyEvents *events)
{
    this->events = events;

    /* registers me */
    instance = this;

    attach_pending  = false;
    connected       = false;
    sof_enabled     = false;
    link_seen       = false;
    high_speed      = false;
    fifo_block_mask = 0;
    for (int i = 0; i < PIPE_NUM; i++) {
        pipe_buf_first[i]  = 0;
        pipe_buf_blocks[i] = 0;
    }

    /* Disable the USB interrupt until connect() */
    R_BSP_IrqDisable(USBHS_USB_INT_RESUME_IRQn);

    /* Route the USBHS_VBUS, USBHS_VBUSEN and USBHS_OVRCURA pins to the USBHS
     * module (VBUS sensing is needed to attach on cable insertion). */
    pin_function(USBHS_VBUS,     RA_PIN_DATA_EXT(RA_PIN_MODE_PERIPHERAL_PP, RA_PIN_PULL_NONE, IOPORT_PERIPHERAL_USB_HS, 0));
    pin_function(USBHS_VBUS_EN,  RA_PIN_DATA_EXT(RA_PIN_MODE_PERIPHERAL_PP, RA_PIN_PULL_NONE, IOPORT_PERIPHERAL_USB_HS, 0));
    pin_function(USBHS_OVERCURA, RA_PIN_DATA_EXT(RA_PIN_MODE_PERIPHERAL_PP, RA_PIN_PULL_NONE, IOPORT_PERIPHERAL_USB_HS, 0));

    /* Start the USBHS module (clear MSTPB12), its registers come up in the
     * reset state: PHY in power-down, PLL held in reset. */
    R_BSP_MODULE_START(FSP_IP_USBHS, 0);

    /* PHY and clock bring-up, following the reset sequence of the manual:
     * controller selection, high-speed selection, PLL input clock, PHY power
     * down release, PLL reset release, PHY clock supply, PLL lock. */
    USB_MX->SYSCFG &= (uint16_t) ~(USB_DCFM | USB_DRPD | USB_DPRPU | USB_USBE | USB_CNEN | USB_HSE);
#if USBPHY_RA8M1_HIGH_SPEED
    USB_MX->SYSCFG |= USB_HSE;
    high_speed = true;
#endif
    USB_MX->PHYSET = (uint16_t)((USB_MX->PHYSET & (uint16_t) ~USB_CLKSEL) | USB_PHY_CLKSEL | USB_DIRPD);
    cpu_delay_1us(1);                                    /* wait 1 us */
    USB_MX->PHYSET &= (uint16_t) ~USB_DIRPD;             /* PHY power down release */
    cpu_delay_1us(1000);                                 /* wait 1 ms */
    USB_MX->PHYSET &= (uint16_t) ~USB_PLLRESET;          /* PLL reset release */
    USB_MX->LPSTS |= USB_SUSPENDM;                       /* supply the PHY clock */

    /* Wait for the PLL lock */
    uint32_t timeout = 1000u;
    while ((USB_MX->PLLSTA & USB_PLLLOCK) == 0u) {
        if (timeout == 0u) {
            break;
        }
        timeout--;
        cpu_delay_1us(10);
    }

    /* Enable the module now that the PHY clock is stable */
    USB_MX->SYSCFG |= USB_USBE;

    /* CPU bus wait for the USB registers and the FIFO ports: 9 access cycles
     * at 120 MHz PCLKA, well above the minimum cycle time of 41 ns. */
    USB_MX->BUSWAIT = USB_BWAIT_7;

    /* Terminating resistance adjustment every 16 seconds */
    USB_MX->PHYSET |= USB_REPSEL_16;

    /* FIFO ports: 32-bit access width */
    USB_MX->CFIFOSEL  = USB_FIFO_MBW;
    USB_MX->D0FIFOSEL = USB_FIFO_MBW;
    USB_MX->D1FIFOSEL = USB_FIFO_MBW;

    /* Reset interrupt enables and pipe states */
    USB_MX->INTENB0 = 0;
    USB_MX->BRDYENB = 0;
    USB_MX->NRDYENB = 0;
    USB_MX->BEMPENB = 0;
    USB_MX->BRDYSTS = 0;
    USB_MX->NRDYSTS = 0;
    USB_MX->BEMPSTS = 0;
    USB_MX->INTSTS0 = 0;

    USB_MX->DCPCFG = 0;
    USB_MX->DCPMAXP = MAX_PACKET_SIZE_EP0;
    USB_MX->DCPCTR = USB_SQSET;

    for (uint16_t i = USB_MIN_PIPE_NO; i < PIPE_NUM; i++) {
        USB_MX->PIPESEL  = i;
        USB_MX->PIPECFG  = 0;
        USB_MX->PIPEBUF  = 0;
        USB_MX->PIPEMAXP = 0;
        USB_MX->PIPEPERI = 0;
        USB_MX->PIPE_CTR[i - 1] = 0;
    }
    USB_MX->PIPESEL = USB_PIPE0;
}

void USBPhyHw::deinit()
{
    disconnect();

    /* Reset the module registers and power it down */
    USB_MX->DVSTCTR0 = 0;
    USB_MX->DCPCTR = USB_SQSET;
    for (uint16_t i = USB_MIN_PIPE_NO; i < PIPE_NUM; i++) {
        USB_MX->PIPE_CTR[i - 1] = 0;
    }
    USB_MX->BRDYENB = 0;
    USB_MX->NRDYENB = 0;
    USB_MX->BEMPENB = 0;
    USB_MX->INTENB0 = 0;
    USB_MX->SYSCFG &= (uint16_t) ~(USB_DPRPU | USB_DRPD | USB_DCFM | USB_USBE | USB_HSE | USB_CNEN);

    R_BSP_MODULE_STOP(FSP_IP_USBHS, 0);

    events = NULL;
}

bool USBPhyHw::powered()
{
    /* VBUS is routed to the USBHS_VBUS pin on this board */
    return (USB_MX->INTSTS0 & USB_VBSTS) != 0u;
}

void USBPhyHw::attach()
{
    attach_pending = false;
    connected = true;

    /* The single-ended receiver is needed to detect reset/idle on the bus */
    USB_MX->SYSCFG |= USB_CNEN;
    /* Connect: pull up D+ */
    USB_MX->SYSCFG |= USB_DPRPU;
}

void USBPhyHw::connect()
{
    /* Force a disconnect first so the host sees a fresh attach when
     * connect() is called again after a previous connection. */
    USB_MX->SYSCFG &= (uint16_t) ~(USB_DPRPU | USB_CNEN);
    if (connected) {
        connected = false;
        cpu_delay_1us(USB_REATTACH_DELAY_US);
    }

    /* Clear all interrupt status */
    USB_MX->INTSTS0 = 0;
    USB_MX->BRDYSTS = 0;
    USB_MX->NRDYSTS = 0;
    USB_MX->BEMPSTS = 0;

    /* Default control pipe */
    USB_MX->DCPCFG = 0;
    USB_MX->DCPMAXP = MAX_PACKET_SIZE_EP0;
    USB_MX->DCPCTR = USB_SQSET;

    /* Pipe 0 interrupts */
    USB_MX->BEMPENB = 1;
    USB_MX->BRDYENB = 1;
    USB_MX->NRDYENB = 0;

    uint16_t enb = USB_VBSE | USB_BRDYE | USB_BEMPE | USB_DVSE | USB_CTRE | USB_RSME;
    if (sof_enabled) {
        enb |= USB_SOFE;
    }
    USB_MX->INTENB0 = enb;

    /* The pull-up is enabled as soon as VBUS is present (see process()) */
    attach_pending = true;

    /* Enable the combined USBHS interrupt in the ICU/NVIC */
    R_BSP_IrqCfgEnable(USBHS_USB_INT_RESUME_IRQn, USB_IRQ_PRIORITY, NULL);

    if (USB_MX->INTSTS0 & USB_VBSTS) {
        attach();
    }
}

void USBPhyHw::disconnect()
{
    attach_pending = false;
    connected = false;

    /* Disable pull up on D+ and the single-ended receiver */
    USB_MX->SYSCFG &= (uint16_t) ~(USB_DPRPU | USB_CNEN);

    /* Stop the USB interrupt */
    R_BSP_IrqDisable(USBHS_USB_INT_RESUME_IRQn);

    USB_MX->INTSTS0 = 0;
    USB_MX->BRDYSTS = 0;
    USB_MX->NRDYSTS = 0;
    USB_MX->BEMPSTS = 0;
    USB_MX->INTENB0 = 0;
    USB_MX->BRDYENB = 0;
    USB_MX->NRDYENB = 0;
    USB_MX->BEMPENB = 0;
}

void USBPhyHw::configure()
{
}

void USBPhyHw::unconfigure()
{
}

void USBPhyHw::sof_enable()
{
    sof_enabled = true;
    /* Enable SOF interrupt */
    USB_MX->INTENB0 |= USB_SOFE;
}

void USBPhyHw::sof_disable()
{
    sof_enabled = false;
    /* Disable SOF interrupt */
    USB_MX->INTENB0 &= (uint16_t) ~USB_SOFE;
}

void USBPhyHw::set_address(uint8_t address)
{
    (void)address;
    /* The peripheral latches the address from the SET_ADDRESS request into
     * USBADDR when the status stage completes. Enabling the DCP buffer
     * acknowledges the status stage. */
    set_pid(USB_PIPE0, USB_PID_BUF);
}

void USBPhyHw::remote_wakeup()
{
    /* Output resume signalling, the module clears WKUP by itself when the
     * signalling is finished. */
    USB_MX->DVSTCTR0 |= USB_WKUP;
}

const usb_ep_table_t *USBPhyHw::endpoint_table()
{
    /* 9 usable pipes in addition to the control pipe. The assignment of the
     * pipes to the endpoints is done dynamically in endpoint_add():
     * bulk endpoints use pipes 1 to 5 (2 KB buffers each at most),
     * isochronous endpoints pipes 1 and 2 and interrupt endpoints pipes 6 to
     * 9 (64 byte packets). */
    static const usb_ep_table_t ra8m1_table = {
        1, // No cost per endpoint - everything allocated up front
        {
            {USB_EP_ATTR_ALLOW_CTRL | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
            {USB_EP_ATTR_ALLOW_ISO | USB_EP_ATTR_ALLOW_BULK | USB_EP_ATTR_ALLOW_INT | USB_EP_ATTR_DIR_IN_AND_OUT, 0, 0},
        }
    };
    return &ra8m1_table;
}

uint32_t USBPhyHw::ep0_set_max_packet(uint32_t max_packet)
{
    (void)max_packet;
    return MAX_PACKET_SIZE_EP0;
}

void USBPhyHw::ep0_setup_read_result(uint8_t *buffer, uint32_t size)
{
    /* mbed always requests _max_packet_size_ep0 bytes, copy only the
     * 8 setup bytes actually captured. */
    if (size > 8) {
        size = 8;
    }
    memcpy(buffer, setup_buffer, size);
}

void USBPhyHw::ep0_read(uint8_t *data, uint32_t size)
{
    if ((data == NULL) || (size == 0)) {
        /* Status stage of a control read (IN direction) transfer.
         * The mbed USBDevice stack arms the status stage immediately
         * after the last ep0_write(), while the IN data packet may
         * still be pending in the DCP FIFO. Do not touch the FIFO here
         * (switching CFIFOSEL or writing BCLR would discard the armed
         * packet) - just enable the DCP buffer so the OUT status token
         * is acknowledged. The CCPL bit completes the transfer in
         * hardware when the RDSS stage is reached. */
        set_pid(USB_PIPE0, USB_PID_BUF);
        return;
    }

    pipe_ctrl[USB_PIPE0].req_size  = size;
    pipe_ctrl[USB_PIPE0].data_cnt  = size;
    pipe_ctrl[USB_PIPE0].p_data    = data;

    chg_curpipe(USB_PIPE0, USB_ISEL_READ);      /* Switch FIFO and pipe number. */
    USB_MX->CFIFOCTR = USB_BCLR;                /* Buffer clear */
    set_pid(USB_PIPE0, USB_PID_BUF);            /* Set BUF */
    USB_MX->BRDYENB |= (1 << USB_PIPE0);        /* Enable ready interrupt */
    USB_MX->NRDYENB |= (1 << USB_PIPE0);        /* Enable not ready interrupt */
}

uint32_t USBPhyHw::ep0_read_result()
{
    return pipe_ctrl[USB_PIPE0].req_size;
}

void USBPhyHw::ep0_write(uint8_t *buffer, uint32_t size)
{
    if ((buffer == NULL) || (size == 0)) {
        set_pid(USB_PIPE0, USB_PID_BUF);            /* Set BUF */
        return;
    }

    pipe_ctrl[USB_PIPE0].req_size  = size;
    pipe_ctrl[USB_PIPE0].data_cnt  = size;
    pipe_ctrl[USB_PIPE0].p_data    = buffer;

    chg_curpipe(USB_PIPE0, USB_ISEL_WRITE);         /* Switch FIFO and pipe number. */
    USB_MX->CFIFOCTR = USB_BCLR;                    /* Buffer clear */
    /* Clear the PIPE0BEMP status bit */
    USB_MX->BEMPSTS = (uint16_t)((~(1 << USB_PIPE0)) & BEMPSTS_MASK);

    /* Peripheral control sequence */
    switch (write_data(USB_PIPE0)) {
        case USB_WRITING :                          /* Continue of data write */
            USB_MX->BRDYENB |= (1 << USB_PIPE0);    /* Enable Ready interrupt */
            USB_MX->NRDYENB |= (1 << USB_PIPE0);    /* Enable Not Ready Interrupt */
            set_pid(USB_PIPE0, USB_PID_BUF);
            break;
        case USB_WRITEEND :                         /* End of data write */
        case USB_WRITESHRT :                        /* End of data write */
            USB_MX->BEMPENB |= (1 << USB_PIPE0);    /* Enable Empty Interrupt */
            USB_MX->NRDYENB |= (1 << USB_PIPE0);    /* Enable Not Ready Interrupt */
            set_pid(USB_PIPE0, USB_PID_BUF);
            break;
        case USB_FIFOERROR :                        /* FIFO access error */
            ctrl_end((uint16_t)USB_DATA_ERR);
            break;
        default :
            break;
    }
}

void USBPhyHw::ep0_stall()
{
    set_pid(USB_PIPE0, USB_PID_STALL);
    run_later_ctrl_comp = false;
}

/* FIFO buffer allocation for pipes 1 to 5. The blocks are 64 bytes, the
 * buffer holds one maximum packet of the endpoint. */
bool USBPhyHw::alloc_pipe_buffer(uint16_t pipe, uint32_t max_packet)
{
    uint32_t blocks = (max_packet + 63u) / 64u;

    if (blocks == 0u) {
        blocks = 1u;
    }
    if (blocks > FIFO_BLOCK_MAX) {
        return false;
    }

    /* First fit over the 128 blocks available for pipes 1 to 5 */
    for (uint32_t first = 0u; (first + blocks) <= FIFO_BLOCK_COUNT; first++) {
        uint32_t span = (blocks == 32u) ? 0xFFFFFFFFu : (((uint32_t)1u << blocks) - 1u);
        if ((fifo_block_mask & (span << first)) == 0u) {
            fifo_block_mask |= span << first;
            pipe_buf_first[pipe]  = (uint8_t)(FIFO_BLOCK_FIRST + first);
            pipe_buf_blocks[pipe] = (uint8_t)blocks;
            return true;
        }
    }

    return false;
}

void USBPhyHw::free_pipe_buffer(uint16_t pipe)
{
    uint32_t blocks = pipe_buf_blocks[pipe];

    if (blocks != 0u) {
        uint32_t span = (blocks == 32u) ? 0xFFFFFFFFu : (((uint32_t)1u << blocks) - 1u);
        fifo_block_mask &= ~(span << (pipe_buf_first[pipe] - FIFO_BLOCK_FIRST));
    }
    pipe_buf_first[pipe]  = 0;
    pipe_buf_blocks[pipe] = 0;
}

bool USBPhyHw::endpoint_add(usb_ep_t endpoint, uint32_t max_packet, usb_ep_type_t type)
{
    uint16_t pipe;
    uint16_t pipecfg = 0;
    volatile uint16_t *p_reg;

    if ((endpoint == 0x00) || (endpoint == 0x80)) {
        /* endpoint 0 */
        return true;
    }

    if ((endpoint & 0x0F) == 0u) {
        return false;
    }

    /* Find a free pipe capable of the transfer type: isochronous endpoints
     * can only use pipes 1 and 2, bulk endpoints prefer pipes 3 to 5 to keep
     * the isochronous capable pipes free and interrupt endpoints can only use
     * pipes 6 to 9. */
    switch (type) {
        case USB_EP_TYPE_ISO:
            for (pipe = USB_MIN_PIPE_NO; pipe <= PIPE_ISO_LAST; pipe++) {
                if (pipe2ep[pipe] == 0) {
                    break;
                }
            }
            if (pipe > PIPE_ISO_LAST) {
                return false;
            }
            break;

        case USB_EP_TYPE_BULK:
            for (pipe = PIPE_ISO_LAST + 1; pipe <= PIPE_BULK_LAST; pipe++) {
                if (pipe2ep[pipe] == 0) {
                    break;
                }
            }
            if (pipe > PIPE_BULK_LAST) {
                /* fall back to the isochronous capable pipes */
                for (pipe = USB_MIN_PIPE_NO; pipe <= PIPE_ISO_LAST; pipe++) {
                    if (pipe2ep[pipe] == 0) {
                        break;
                    }
                }
                if (pipe > PIPE_ISO_LAST) {
                    return false;
                }
            }
            break;

        case USB_EP_TYPE_INT:
            for (pipe = PIPE_INT_FIRST; pipe <= PIPE_INT_LAST; pipe++) {
                if (pipe2ep[pipe] == 0) {
                    break;
                }
            }
            if (pipe > PIPE_INT_LAST) {
                return false;
            }
            /* Interrupt pipes have fixed 64 byte buffers */
            if (max_packet > 64u) {
                return false;
            }
            break;

        default:
            return false;
    }

    if ((type != USB_EP_TYPE_INT) && (alloc_pipe_buffer(pipe, max_packet) == false)) {
        return false;
    }

    switch (type) {
        case USB_EP_TYPE_ISO:
            pipecfg = USB_TYPFIELD_ISO;
            break;
        case USB_EP_TYPE_INT:
            pipecfg = USB_TYPFIELD_INT;
            break;
        case USB_EP_TYPE_BULK:
        default:
            pipecfg = USB_TYPFIELD_BULK;
            break;
    }
    pipecfg |= (endpoint & 0x80) ? USB_DIR_P_IN : USB_DIR_P_OUT;
    pipecfg |= (endpoint & 0x0F);
    pipecfg |= (USB_BFREOFF | USB_CFG_DBLBOFF | USB_CFG_CNTMDOFF);

    /* Interrupt Disable */
    USB_MX->BRDYENB &= (uint16_t) ~(1 << pipe);
    USB_MX->NRDYENB &= (uint16_t) ~(1 << pipe);
    USB_MX->BEMPENB &= (uint16_t) ~(1 << pipe);

    set_pid(pipe, USB_PID_NAK);

    /* Deselect the pipe from the CFIFO port before reconfiguring it */
    if ((USB_MX->CFIFOSEL & USB_CURPIPE) == pipe) {
        chg_curpipe(USB_PIPE0, USB_ISEL_READ);
    }

    /* PIPE configuration (the buffer number of pipes 6 to 9 is fixed in
     * hardware, writing zero selects their 64 byte buffer) */
    p_reg = get_pipectr_reg(pipe);
    USB_MX->PIPESEL  = pipe;                    /* Pipe select */
    USB_MX->PIPECFG  = pipecfg;
    if (type == USB_EP_TYPE_INT) {
        USB_MX->PIPEBUF = 0;
    } else {
        USB_MX->PIPEBUF = (uint16_t)(((uint16_t)(pipe_buf_blocks[pipe] - 1u) << USB_PBUF_BUFSIZE_POS)
                                     | pipe_buf_first[pipe]);
    }
    USB_MX->PIPEMAXP = (uint16_t)max_packet;
    USB_MX->PIPEPERI = 0;

    /* Clear the transaction counter */
    p_reg = get_pipetre_reg(pipe);
    if (p_reg != NULL) {
        *p_reg = (uint16_t)(*p_reg & (uint16_t) ~USB_TRENB);
        *p_reg |= USB_TRCLR;
    }

    /* Set toggle bit to DATA0 */
    p_reg = get_pipectr_reg(pipe);
    *p_reg |= USB_SQCLR;
    /* Buffer Clear */
    *p_reg |= USB_ACLRM;
    *p_reg &= (uint16_t) ~USB_ACLRM;
    /* Clear the CSSTS flag */
    *p_reg |= USB_CSCLR;

    /* Interrupt status clear */
    USB_MX->BRDYSTS = (uint16_t)((~(1 << pipe)) & BRDYSTS_MASK);
    USB_MX->NRDYSTS = (uint16_t)((~(1 << pipe)) & NRDYSTS_MASK);
    USB_MX->BEMPSTS = (uint16_t)((~(1 << pipe)) & BEMPSTS_MASK);
    USB_MX->PIPESEL = USB_PIPE0;

    pipe2ep[pipe] = endpoint;
    pipe_ctrl[pipe].enable = false;
    pipe_ctrl[pipe].status = USB_DATA_NONE;

    return true;
}

/* Disable a pipe and return its registers to the reset state, the pipe must
 * not be selected by a FIFO port afterwards. */
void USBPhyHw::clear_pipe(uint16_t pipe)
{
    volatile uint16_t *p_reg;

    /* Interrupt Disable */
    USB_MX->BRDYENB &= (uint16_t) ~(1 << pipe);
    USB_MX->NRDYENB &= (uint16_t) ~(1 << pipe);
    USB_MX->BEMPENB &= (uint16_t) ~(1 << pipe);

    set_pid(pipe, USB_PID_NAK);

    /* Deselect the pipe from the CFIFO port */
    if ((USB_MX->CFIFOSEL & USB_CURPIPE) == pipe) {
        chg_curpipe(USB_PIPE0, USB_ISEL_READ);
    }

    /* PIPE Configuration */
    USB_MX->PIPESEL  = pipe;                    /* Pipe select */
    USB_MX->PIPECFG  = 0;
    USB_MX->PIPEBUF  = 0;
    USB_MX->PIPEMAXP = 0;
    USB_MX->PIPEPERI = 0;

    /* Disable Transaction count */
    p_reg = get_pipetre_reg(pipe);
    if (p_reg != NULL) {
        *p_reg &= (uint16_t) ~USB_TRENB;
        *p_reg |= USB_TRCLR;
    }

    p_reg = get_pipectr_reg(pipe);
    /* Set toggle bit to DATA0 */
    *p_reg |= USB_SQCLR;
    /* Buffer Clear */
    *p_reg |= USB_ACLRM;
    *p_reg &= (uint16_t) ~USB_ACLRM;
    /* Clear the CSSTS flag */
    *p_reg |= USB_CSCLR;

    /* Interrupt status clear */
    USB_MX->BRDYSTS = (uint16_t)((~(1 << pipe)) & BRDYSTS_MASK);
    USB_MX->NRDYSTS = (uint16_t)((~(1 << pipe)) & NRDYSTS_MASK);
    USB_MX->BEMPSTS = (uint16_t)((~(1 << pipe)) & BEMPSTS_MASK);
    USB_MX->PIPESEL = USB_PIPE0;

    free_pipe_buffer(pipe);

    pipe_ctrl[pipe].enable = false;
    pipe_ctrl[pipe].status = USB_DATA_NONE;
}

void USBPhyHw::endpoint_remove(usb_ep_t endpoint)
{
    uint16_t pipe = EP2PIPE(endpoint);

    if (pipe == 0) {
        return;
    }

    clear_pipe(pipe);

    pipe2ep[pipe] = 0;
}

void USBPhyHw::endpoint_stall(usb_ep_t endpoint)
{
    uint16_t pipe = EP2PIPE(endpoint);

    if (pipe == 0) {
        return;
    }

    set_pid(pipe, USB_PID_STALL);

    pipe_ctrl[pipe].enable = false;
    pipe_ctrl[pipe].status = USB_DATA_STALL;
}

void USBPhyHw::endpoint_unstall(usb_ep_t endpoint)
{
    uint16_t pipe = EP2PIPE(endpoint);

    if (pipe == 0) {
        return;
    }

    set_pid(pipe, USB_PID_NAK);

    /* Set toggle bit to DATA0 */
    *get_pipectr_reg(pipe) |= USB_SQCLR;
    /* Buffer Clear */
    *get_pipectr_reg(pipe) |= USB_ACLRM;
    *get_pipectr_reg(pipe) &= (uint16_t) ~USB_ACLRM;

    pipe_ctrl[pipe].enable = false;
    pipe_ctrl[pipe].status = USB_DATA_NONE;
}

bool USBPhyHw::endpoint_read(usb_ep_t endpoint, uint8_t *data, uint32_t size)
{
    uint16_t mxps;
    uint16_t trncnt;
    volatile uint16_t *p_reg;
    uint16_t pipe = EP2PIPE(endpoint);

    if (pipe == 0) {
        return false;
    }

    if (pipe_ctrl[pipe].status == USB_DATA_STALL) {
        return false;
    }

    if (size == 0u) {
        return false;
    }

    pipe_ctrl[pipe].status   = USB_DATA_READING;
    pipe_ctrl[pipe].req_size = size;
    pipe_ctrl[pipe].data_cnt = size;
    pipe_ctrl[pipe].p_data   = data;
    pipe_ctrl[pipe].enable   = true;

    set_pid(pipe, USB_PID_NAK);                                     /* Set NAK */

    USB_MX->BEMPSTS = (uint16_t)((~(1 << pipe)) & BEMPSTS_MASK);    /* BEMP Status Clear */
    USB_MX->BRDYSTS = (uint16_t)((~(1 << pipe)) & BRDYSTS_MASK);    /* BRDY Status Clear */
    USB_MX->NRDYSTS = (uint16_t)((~(1 << pipe)) & NRDYSTS_MASK);    /* NRDY Status Clear */

    chg_curpipe(pipe, USB_ISEL_READ);                               /* Switch FIFO and pipe number. */
    USB_MX->CFIFOCTR = USB_BCLR;                                    /* Clear BCLR */

    /* Max Packet Size */
    USB_MX->PIPESEL = pipe;                                         /* Pipe select */
    mxps = (uint16_t)(USB_MX->PIPEMAXP & USB_MXPS);
    /* Data size check */
    if ((size % mxps) == (uint32_t)0u) {
        trncnt = (uint16_t)(size / mxps);
    } else {
        trncnt = (uint16_t)((size / mxps) + (uint32_t)1u);
    }

    /* Set Transaction counter */
    p_reg = get_pipetre_reg(pipe);
    if (p_reg != NULL) {
        *p_reg |= USB_TRCLR;
    }
    p_reg = get_pipetrn_reg(pipe);
    if (p_reg != NULL) {
        *p_reg = trncnt;
    }
    p_reg = get_pipetre_reg(pipe);
    if (p_reg != NULL) {
        *p_reg |= USB_TRENB;
    }

    p_reg = get_pipectr_reg(pipe);
    /* Buffer Clear */
    *p_reg |= USB_ACLRM;
    *p_reg &= (uint16_t) ~USB_ACLRM;
    /* Clear the CSSTS flag */
    *p_reg |= USB_CSCLR;

    set_pid(pipe, USB_PID_BUF);                                     /* Set BUF */
    USB_MX->BRDYENB |= (1 << pipe);                                 /* Enable Ready Interrupt */
    USB_MX->NRDYENB |= (1 << pipe);                                 /* Enable Not Ready Interrupt */

    return true;
}

uint32_t USBPhyHw::endpoint_read_result(usb_ep_t endpoint)
{
    uint16_t pipe = EP2PIPE(endpoint);

    if (pipe == 0) {
        return 0;
    }

    return pipe_ctrl[pipe].req_size;
}

bool USBPhyHw::endpoint_write(usb_ep_t endpoint, uint8_t *data, uint32_t size)
{
    volatile uint16_t *p_reg;
    uint16_t pipe = EP2PIPE(endpoint);

    if (pipe == 0) {
        return false;
    }

    if (pipe_ctrl[pipe].status == USB_DATA_STALL) {
        return false;
    }

    pipe_ctrl[pipe].status   = USB_DATA_WRITING;
    pipe_ctrl[pipe].req_size = size;
    pipe_ctrl[pipe].data_cnt = size;
    pipe_ctrl[pipe].p_data   = data;
    pipe_ctrl[pipe].enable   = true;

    set_pid(pipe, USB_PID_NAK);                                     /* Set NAK */

    USB_MX->BEMPSTS = (uint16_t)((~(1 << pipe)) & BEMPSTS_MASK);    /* BEMP Status Clear */
    USB_MX->BRDYSTS = (uint16_t)((~(1 << pipe)) & BRDYSTS_MASK);    /* BRDY Status Clear */
    USB_MX->NRDYSTS = (uint16_t)((~(1 << pipe)) & NRDYSTS_MASK);    /* NRDY Status Clear */

    p_reg = get_pipectr_reg(pipe);
    /* Buffer Clear */
    *p_reg |= USB_ACLRM;
    *p_reg &= (uint16_t) ~USB_ACLRM;
    /* Clear the CSSTS flag */
    *p_reg |= USB_CSCLR;

    buf_to_fifo(pipe);                                              /* Buffer to FIFO data write */
    set_pid(pipe, USB_PID_BUF);                                     /* Set BUF */

    return true;
}

void USBPhyHw::endpoint_abort(usb_ep_t endpoint)
{
    uint16_t pipe = EP2PIPE(endpoint);

    if (pipe == 0) {
        return;
    }

    forced_termination(pipe, (uint16_t)USB_DATA_NONE);
}

void USBPhyHw::process()
{
    /* Register Save */
    uint16_t intsts0 = USB_MX->INTSTS0;

    uint16_t brdysts = USB_MX->BRDYSTS;
    uint16_t nrdysts = USB_MX->NRDYSTS;
    uint16_t bempsts = USB_MX->BEMPSTS;
    uint16_t intenb0 = USB_MX->INTENB0;
    uint16_t brdyenb = USB_MX->BRDYENB;
    uint16_t nrdyenb = USB_MX->NRDYENB;
    uint16_t bempenb = USB_MX->BEMPENB;

    /* Interrupt status get */
    uint16_t ists0 = (uint16_t)(intsts0 & intenb0);
    uint16_t bsts  = (uint16_t)(brdysts & brdyenb);
    uint16_t nsts  = (uint16_t)(nrdysts & nrdyenb);
    uint16_t ests  = (uint16_t)(bempsts & bempenb);

    uint16_t i;

    if ((intsts0 & USB_SOFR) != 0u) {
        /* The SOFR flag is set whenever a SOF packet is received, whether
         * or not the interrupt is enabled. */
        link_seen = true;
    }

    if ((intsts0 & (USB_VBINT | USB_RESM | USB_SOFR | USB_DVST |
                    USB_CTRT | USB_BEMP | USB_NRDY | USB_BRDY)) == 0u) {
        USB_DBG_INC(18);
        return;
    }

    USB_DBG_SET(11, intsts0);

    /***** Processing USB bus signal *****/
    /***** Resume signal *****/
    if ((ists0 & USB_RESM) == USB_RESM) {
        USB_MX->INTSTS0 = (uint16_t)~USB_RESM;
        USB_DBG_INC(1);
        events->suspend(false);
    }

    /***** VBUS change: attach on cable insertion, detach on removal *****/
    else if ((ists0 & USB_VBINT) == USB_VBINT) {
        USB_MX->INTSTS0 = (uint16_t)~USB_VBINT;
        USB_DBG_INC(2);
        if ((USB_MX->INTSTS0 & USB_VBSTS) != 0u) {
            if (attach_pending) {
                attach();
            }
        } else {
            /* Cable removed: drop the pull-up, the host resets the device
             * when it is plugged in again. High-speed operation is enabled
             * again for the next connection. */
            USB_MX->SYSCFG &= (uint16_t) ~(USB_DPRPU | USB_CNEN);
            attach_pending = true;
#if USBPHY_RA8M1_HIGH_SPEED
            if (!high_speed) {
                high_speed = true;
                USB_MX->SYSCFG |= USB_HSE;
            }
#endif
        }
    }

    /***** SOFR change *****/
    else if ((ists0 & USB_SOFR) == USB_SOFR) {
        USB_MX->INTSTS0 = (uint16_t)~USB_SOFR;
        USB_DBG_INC(3);
        events->sof(USB_MX->FRMNUM & 0x07FFu);
    }

    /***** Processing device state *****/
    /***** DVST change *****/
    else if ((ists0 & USB_DVST) == USB_DVST) {
        USB_MX->INTSTS0 = (uint16_t)~USB_DVST;
        USB_DBG_INC(4);

        switch ((uint16_t)(intsts0 & USB_DVSQ)) {
            case USB_DS_POWR :
                break;
            case USB_DS_DFLT :
                /* USB bus reset */
                USB_MX->INTSTS0 = (uint16_t)~USB_SOFR;
                link_seen = false;

                USB_MX->DCPCFG = 0;                    /* DCP configuration register */
                USB_MX->DCPMAXP = MAX_PACKET_SIZE_EP0; /* DCP maxpacket size register */

                /* Set the DCP PID to BUF so the hardware ACKs SETUP tokens. */
                set_pid(USB_PIPE0, USB_PID_BUF);

                /* Remove all endpoints except endpoint 0 */
                for (i = USB_MIN_PIPE_NO; i < PIPE_NUM; i++) {
                    if (pipe2ep[i] != 0) {
                        forced_termination(i, (uint16_t)USB_DATA_NONE);

                        clear_pipe(i);
                        pipe2ep[i] = 0;
                    }
                }

                events->reset();
                break;
            case USB_DS_ADDS :
                break;
            case USB_DS_CNFG :
                break;
            case USB_DS_SPD_DFLT :
                /* No traffic at all after the reset handshake: the host did
                 * not start high-speed communication, attach again as a
                 * full-speed device. */
                if (high_speed && !link_seen) {
                    fall_back_to_full_speed();
                    break;
                }
                events->suspend(true);
                break;
            case USB_DS_SPD_POWR :
            case USB_DS_SPD_ADDR :
            case USB_DS_SPD_CNFG :
                events->suspend(true);
                break;
            default :
                break;
        }
    }

    /***** Processing PIPE0 data *****/
    else if (((ists0 & USB_BRDY) == USB_BRDY) && ((bsts & USB_BITSET(USB_PIPE0)) == USB_BITSET(USB_PIPE0))) {
        /* ==== BRDY PIPE0 ==== */
        USB_MX->BRDYSTS = (uint16_t)((~USB_BITSET(USB_PIPE0)) & BRDYSTS_MASK);
        USB_DBG_INC(5);

        /* When operating by the peripheral function, usb_brdy_pipe() is executed with PIPEx request because */
        /* two BRDY messages are issued even when the demand of PIPE0 and PIPEx has been generated at the same time. */
        if ((USB_MX->CFIFOSEL & USB_ISEL_WRITE) == USB_ISEL_WRITE) {
            switch (write_data(USB_PIPE0)) {
                case USB_WRITEEND :
                case USB_WRITESHRT :
                    USB_MX->BRDYENB &= (uint16_t) ~(1 << USB_PIPE0);
                    break;
                case USB_WRITING :
                    set_pid(USB_PIPE0, USB_PID_BUF);
                    break;
                case USB_FIFOERROR :
                    ctrl_end((uint16_t)USB_DATA_ERR);
                    break;
                default :
                    break;
            }
            events->ep0_in();
        } else {
            switch (read_data(USB_PIPE0)) {
                case USB_READEND :
                case USB_READSHRT :
                    USB_MX->BRDYENB &= (uint16_t) ~(1 << USB_PIPE0);
                    pipe_ctrl[USB_PIPE0].req_size -= pipe_ctrl[USB_PIPE0].data_cnt;
                    break;
                case USB_READING :
                    set_pid(USB_PIPE0, USB_PID_BUF);
                    break;
                case USB_READOVER :
                    ctrl_end((uint16_t)USB_DATA_OVR);
                    pipe_ctrl[USB_PIPE0].req_size -= pipe_ctrl[USB_PIPE0].data_cnt;
                    break;
                case USB_FIFOERROR :
                    ctrl_end((uint16_t)USB_DATA_ERR);
                    break;
                default :
                    break;
            }
            events->ep0_out();
        }
    } else if (((ists0 & USB_BEMP) == USB_BEMP) && ((ests & USB_BITSET(USB_PIPE0)) == USB_BITSET(USB_PIPE0))) {
        /* ==== BEMP PIPE0 ==== */
        USB_MX->BEMPSTS = (uint16_t)((~USB_BITSET(USB_PIPE0)) & BEMPSTS_MASK);
        USB_DBG_INC(6);

        events->ep0_in();
    } else if (((ists0 & USB_NRDY) == USB_NRDY) && ((nsts & USB_BITSET(USB_PIPE0)) == USB_BITSET(USB_PIPE0))) {
        /* ==== NRDY PIPE0 ==== */
        USB_MX->NRDYSTS = (uint16_t)((~USB_BITSET(USB_PIPE0)) & NRDYSTS_MASK);
        USB_DBG_INC(16);
        /* Non processing. */
    }

    /***** Processing setup transaction *****/
    else if ((ists0 & USB_CTRT) == USB_CTRT) {
        USB_MX->INTSTS0 = (uint16_t)~USB_CTRT;
        USB_DBG_INC(7);
        USB_DBG_SET(12, intsts0);
        USB_DBG_SET(13, USB_MX->DCPCTR);
        USB_DBG_SET(14, USB_MX->USBREQ);
        link_seen = true;

        /* CTSQ reloading */
        uint16_t stginfo = (uint16_t)(intsts0 & USB_CTSQ);
        if (stginfo != USB_CS_IDST) {
            if (((USB_CS_RDDS == stginfo) || (USB_CS_WRDS == stginfo)) || (USB_CS_WRND == stginfo)) {
                /* Save request register */
                uint16_t *bufO = &setup_buffer[0];

                USB_MX->INTSTS0 = (uint16_t)~USB_VALID;
                *bufO++ = USB_MX->USBREQ;     /* data[0] <= bmRequestType, data[1] <= bRequest */
                *bufO++ = USB_MX->USBVAL;     /* data[2] data[3] <= wValue */
                *bufO++ = USB_MX->USBINDX;    /* data[4] data[5] <= wIndex */
                *bufO++ = USB_MX->USBLENG;    /* data[6] data[7] <= wLength */
            }
        }

        /* Switch on the control transfer stage (CTSQ). */
        switch (stginfo) {
            case USB_CS_IDST :  /* Idle or setup stage */
                break;
            case USB_CS_RDDS :  /* Control read data stage */
                events->ep0_setup();
                break;
            case USB_CS_WRDS :  /* Control write data stage */
                events->ep0_setup();
                break;
            case USB_CS_WRND :  /* Status stage of a control write where there is no data stage. */
                events->ep0_setup();
                run_later_ctrl_comp = true;
                break;
            case USB_CS_RDSS :  /* Control read status stage */
                USB_MX->DCPCTR |= USB_CCPL;
                break;
            case USB_CS_WRSS :  /* Control write status stage */
                USB_MX->DCPCTR |= USB_CCPL;
                break;
            case USB_CS_SQER :  /* Control sequence error */
            default :           /* Illegal */
                ctrl_end((uint16_t)USB_DATA_ERR);
                break;
        }
    }

    /***** Processing PIPE1-PIPE9 data *****/
    else if ((ists0 & USB_BRDY) == USB_BRDY) {
        /* ==== BRDY PIPEx ==== */
        USB_MX->BRDYSTS = (uint16_t)((~bsts) & BRDYSTS_MASK);
        USB_DBG_INC(8);

        for (i = USB_MIN_PIPE_NO; i < PIPE_NUM; i++) {
            if ((bsts & USB_BITSET(i)) != 0u) {
                /* Interrupt check */
                if (pipe_ctrl[i].enable) {
                    USB_MX->PIPESEL = i;    /* Pipe select */
                    if (USB_DIR_P_IN == (uint16_t)(USB_MX->PIPECFG & USB_DIRFIELD)) {
                        /* write */
                        buf_to_fifo(i);         /* Buffer to FIFO data write */
                        events->in(PIPE2EP(i));
                    } else {
                        /* read */
                        fifo_to_buf(i);         /* FIFO to Buffer data read */
                        events->out(PIPE2EP(i));
                    }
                }
            }
        }
    } else if ((ists0 & USB_BEMP) == USB_BEMP) {
        /* ==== BEMP PIPEx ==== */
        USB_MX->BEMPSTS = (uint16_t)((~ests) & BEMPSTS_MASK);
        USB_DBG_INC(9);

        for (i = USB_MIN_PIPE_NO; i < PIPE_NUM; i++) {
            if ((ests & USB_BITSET(i)) != 0u) {
                /* Interrupt check */
                if (pipe_ctrl[i].enable) {
                    /* MAX packet size error ? */
                    if (((get_pid(i) & USB_PID_STALL) == USB_PID_STALL) || ((get_pid(i) & USB_PID_STALL2) == USB_PID_STALL2)) {
                        forced_termination(i, (uint16_t)USB_DATA_STALL);
                    } else {
                        if ((i >= PIPE_INT_FIRST) || ((*get_pipectr_reg(i) & USB_INBUFM) != USB_INBUFM)) {
                            data_end(i, (uint16_t)USB_DATA_NONE);       /* End of data transfer */
                        } else {
                            USB_MX->BEMPENB |= (1 << i);
                        }
                    }
                    events->in(PIPE2EP(i));
                }
            }
        }
    } else if ((ists0 & USB_NRDY) == USB_NRDY) {
        /* ==== NRDY PIPEx ==== */
        USB_MX->NRDYSTS = (uint16_t)((~nsts) & NRDYSTS_MASK);
        USB_DBG_INC(10);

        for (i = USB_MIN_PIPE_NO; i < PIPE_NUM; i++) {
            if ((nsts & USB_BITSET(i)) != 0u) {
                /* Interrupt check */
                if (pipe_ctrl[i].enable) {
                    if (((get_pid(i) & USB_PID_STALL) != USB_PID_STALL) && ((get_pid(i) & USB_PID_STALL2) != USB_PID_STALL2)) {
                        set_pid(i, USB_PID_BUF);
                    }
                }
            }
        }
    } else {
        /* Non processing. */
        USB_DBG_INC(17);
    }
}

void USBPhyHw::_usbisr(void)
{
    if ((instance == NULL) || (instance->events == NULL)) {
        return;
    }

    run_later_ctrl_comp = false;

    instance->events->start_process();

    if (run_later_ctrl_comp) {
        /* Complete the status stage of a no-data control write (e.g.
         * SET_ADDRESS / SET_CONFIGURATION) in hardware. */
        USB_MX->DCPCTR &= (~USB_PID);
        USB_MX->DCPCTR |= USB_PID_BUF;
        USB_MX->DCPCTR |= USB_CCPL;
    }
}

void USBPhyHw::fall_back_to_full_speed()
{
    high_speed = false;
    USB_DBG_INC(19);

    /* HSE may only be changed while the pull-up is disabled, so the device
     * is detached first and attached again as a full-speed device. */
    USB_MX->SYSCFG &= (uint16_t) ~(USB_DPRPU | USB_CNEN);
    cpu_delay_1us(USB_REATTACH_DELAY_US);
    USB_MX->SYSCFG &= (uint16_t) ~USB_HSE;
    attach();
}

void USBPhyHw::chg_curpipe(uint16_t pipe, uint16_t isel)
{
    uint16_t buf;

    buf  = USB_MX->CFIFOSEL;
    buf &= (uint16_t)(~(USB_RCNT | USB_ISEL | USB_CURPIPE | USB_MBW));
    buf |= (uint16_t)((USB_RCNT | isel | pipe | USB_FIFO_MBW) & (USB_RCNT | USB_ISEL | USB_CURPIPE | USB_MBW));
    USB_MX->CFIFOSEL = buf;

    /* The CURPIPE field reflects the new value once the FIFO port has
     * actually been switched. */
    uint32_t timeout = 10000u;
    do {
        cpu_delay_1us(1);
        buf = USB_MX->CFIFOSEL;
        if (timeout == 0u) {
            break;
        }
        timeout--;
    } while ((buf & (uint16_t)(USB_ISEL | USB_CURPIPE)) != (uint16_t)(isel | pipe));
}

uint16_t USBPhyHw::is_set_frdy(uint16_t pipe, uint16_t isel)
{
    uint16_t buffer;

    chg_curpipe(pipe, isel);                    /* Changes the FIFO port by the pipe. */
    for (uint32_t retry = 0u; retry < 100u; retry++) {
        buffer = USB_MX->CFIFOCTR;
        if ((uint16_t)(buffer & USB_FRDY) == USB_FRDY) {
            return (buffer);
        }
        cpu_delay_1us(10);
    }

    return (USB_FIFOERROR);
}

uint8_t *USBPhyHw::read_fifo(uint16_t pipe, uint16_t count, uint8_t *read_p)
{
    uint32_t data;
    uint16_t odd;

    (void)pipe;

    /* 32-bit FIFO access. The port can also be read with a 32-bit access
     * when only 1 to 3 bytes are left, the valid bytes come first (little
     * endian), so the access width never has to be changed on reads. */
    for (uint16_t words = (uint16_t)(count >> 2); (words != 0u); --words) {
        data = USB_MX->CFIFO;
        memcpy(read_p, &data, sizeof(data));
        read_p += sizeof(data);
    }

    odd = (uint16_t)(count & 0x0003u);
    if (odd != 0u) {
        data = USB_MX->CFIFO;
        memcpy(read_p, &data, odd);
        read_p += odd;
    }

    return read_p;
}

uint16_t USBPhyHw::read_data(uint16_t pipe)
{
    uint16_t count;
    uint16_t buffer;
    uint16_t mxps;
    uint16_t dtln;
    uint16_t end_flag;

    /* Changes FIFO port by the pipe. */
    buffer = is_set_frdy(pipe, 0);
    if (buffer == USB_FIFOERROR) {
        return (USB_FIFOERROR);                 /* FIFO access error */
    }
    dtln = (uint16_t)(buffer & USB_DTLN);

    /* Max Packet Size */
    if (pipe == USB_PIPE0) {
        mxps = (uint16_t)(USB_MX->DCPMAXP & USB_MAXP);
    } else {
        USB_MX->PIPESEL = pipe;         /* Pipe select */
        mxps = (uint16_t)(USB_MX->PIPEMAXP & USB_MXPS);
    }

    if (pipe_ctrl[pipe].data_cnt < dtln) {
        /* Buffer Over ? */
        end_flag = USB_READOVER;
        set_pid(pipe, USB_PID_NAK);             /* Set NAK */
        count = (uint16_t)pipe_ctrl[pipe].data_cnt;
        pipe_ctrl[pipe].data_cnt = dtln;
    } else if (pipe_ctrl[pipe].data_cnt == dtln) {
        /* Just Receive Size */
        count = dtln;
        if ((count == 0) || ((dtln % mxps) != 0)) {
            /* Just Receive Size */
            /* Peripheral Function */
            end_flag = USB_READSHRT;
        } else {
            end_flag = USB_READEND;
            set_pid(pipe, USB_PID_NAK);         /* Set NAK */
        }
    } else {
        /* Continuous Receive data */
        count = dtln;
        end_flag = USB_READING;
        if (count == 0) {
            /* Null Packet receive */
            end_flag = USB_READSHRT;
            set_pid(pipe, USB_PID_NAK);         /* Set NAK */
        }
        if ((count % mxps) != 0) {
            /* Short Packet receive */
            end_flag = USB_READSHRT;
            set_pid(pipe, USB_PID_NAK);         /* Set NAK */
        }
    }

    if (dtln == 0) { /* 0 length packet */
        USB_MX->CFIFOCTR = USB_BCLR;                      /* Clear BCLR */
    } else {
        pipe_ctrl[pipe].p_data = read_fifo(pipe, count, pipe_ctrl[pipe].p_data);
    }
    pipe_ctrl[pipe].data_cnt -= count;

    return end_flag;
}

void USBPhyHw::fifo_to_buf(uint16_t pipe)
{
    /* Check FIFO access sequence */
    switch (read_data(pipe)) {
        case USB_READING :                                      /* Continue of data read */
            break;
        case USB_READEND :                                      /* End of data read */
            data_end(pipe, (uint16_t)USB_DATA_OK);
            pipe_ctrl[pipe].req_size -= pipe_ctrl[pipe].data_cnt;
            break;
        case USB_READSHRT :                                     /* End of data read */
            data_end(pipe, (uint16_t)USB_DATA_SHT);
            pipe_ctrl[pipe].req_size -= pipe_ctrl[pipe].data_cnt;
            break;
        case USB_READOVER :                                     /* Buffer over */
            forced_termination(pipe, (uint16_t)USB_DATA_OVR);
            pipe_ctrl[pipe].req_size -= pipe_ctrl[pipe].data_cnt;
            break;
        case USB_FIFOERROR :                                    /* FIFO access error */
        default:
            forced_termination(pipe, (uint16_t)USB_DATA_ERR);
            break;
    }
}

void USBPhyHw::set_mbw(uint16_t mbw)
{
    /* The access width of the FIFO port, only reduced while data is
     * written (32 -> 16 -> 8 bit). */
    USB_MX->CFIFOSEL = (uint16_t)(USB_MX->CFIFOSEL & (uint16_t) ~USB_MBW);
    USB_MX->CFIFOSEL = (uint16_t)(USB_MX->CFIFOSEL | mbw);
}

uint8_t *USBPhyHw::write_fifo(uint16_t pipe, uint16_t count, uint8_t *write_p)
{
    uint32_t data;
    uint16_t odd;

    (void)pipe;

    /* The bulk of the packet is written with 32-bit accesses to the CFIFO
     * port. The trailing 2 or 1 bytes of a packet which is not a multiple
     * of 4 bytes are written through the upper half of the port with the
     * access width reduced accordingly (mirrors the FSP usb_pstd_write_fifo
     * path of the high-speed module). */
    for (uint16_t words = (uint16_t)(count >> 2); (words != 0u); --words) {
        memcpy(&data, write_p, sizeof(data));
        USB_MX->CFIFO = data;
        write_p += sizeof(data);
    }

    odd = (uint16_t)(count & 0x0003u);
    if (odd != 0u) {
        if ((odd & 0x0002u) != 0u) {
            set_mbw(USB_MBW_16);                   /* 16-bit access */
            memcpy(&data, write_p, sizeof(uint16_t));
            USB_MX->CFIFOH = (uint16_t)data;
            write_p += sizeof(uint16_t);
        }
        if ((odd & 0x0001u) != 0u) {
            set_mbw(USB_MBW_8);                    /* 8-bit access */
            USB_MX->CFIFOHH = *write_p;
            write_p++;
        }
        set_mbw(USB_FIFO_MBW);                     /* back to 32-bit accesses */
    }

    return write_p;
}

uint16_t USBPhyHw::write_data(uint16_t pipe)
{
    uint16_t size;
    uint16_t count;
    uint16_t mxps;
    uint16_t end_flag;
    uint16_t buffer;

    /* Max Packet Size */
    if (pipe == USB_PIPE0) {
        mxps = (uint16_t)(USB_MX->DCPMAXP & USB_MAXP);
    } else {
        USB_MX->PIPESEL = pipe;    /* Pipe select */
        mxps = (uint16_t)(USB_MX->PIPEMAXP & USB_MXPS);
    }

    /* Data buffer size: the pipes run in the discontinuous transfer mode, so
     * only a single max-packet sized chunk can be written to the pipe buffer
     * at a time. */
    size = mxps;

    /* Data size check */
    if (pipe_ctrl[pipe].data_cnt <= (uint32_t)size) {
        count = (uint16_t)pipe_ctrl[pipe].data_cnt;
        if (count == 0) {
            end_flag = USB_WRITESHRT;                   /* Null Packet is end of write */
        } else if ((count % mxps) != 0) {
            end_flag = USB_WRITESHRT;                   /* Short Packet is end of write */
        } else {
            end_flag = USB_WRITEEND;                    /* Just Send Size */
        }
    } else {
        /* Write continues */
        end_flag = USB_WRITING;
        count = size;
    }

    /* Changes FIFO port by the pipe. */
    if (pipe == USB_PIPE0) {
        buffer = is_set_frdy(pipe, USB_ISEL_WRITE);
    } else {
        buffer = is_set_frdy(pipe, 0);
    }

    if (buffer == USB_FIFOERROR) {
        return (USB_FIFOERROR);
    }

    pipe_ctrl[pipe].p_data = write_fifo(pipe, count, pipe_ctrl[pipe].p_data);

    /* Check data count to remain */
    if (pipe_ctrl[pipe].data_cnt < (uint32_t)size) {
        pipe_ctrl[pipe].data_cnt = 0u;                  /* Clear data count */

        if ((USB_MX->CFIFOCTR & USB_BVAL) == 0u) {                /* Check BVAL */
            USB_MX->CFIFOCTR = USB_BVAL;                         /* Short Packet */
        }
    } else {
        pipe_ctrl[pipe].data_cnt -= count;              /* Total data count - count */
    }

    return end_flag;
}

void USBPhyHw::buf_to_fifo(uint16_t pipe)
{
    /* Disable Ready Interrupt */
    USB_MX->BRDYENB &= (uint16_t) ~(1 << pipe);

    /* Peripheral control sequence */
    switch (write_data(pipe)) {
        case USB_WRITING:                           /* Continue of data write */
            USB_MX->BRDYENB |= (1 << pipe);         /* Enable Ready Interrupt */
            USB_MX->NRDYENB |= (1 << pipe);         /* Enable Not Ready Interrupt */
            break;
        case USB_WRITEEND:                          /* End of data write */
        case USB_WRITESHRT:                         /* End of data write */
            USB_MX->BEMPENB |= (1 << pipe);         /* Enable Empty Interrupt */
            USB_MX->NRDYENB |= (1 << pipe);         /* Enable Not Ready Interrupt */
            break;
        case USB_FIFOERROR:                         /* FIFO access error */
        default:
            forced_termination(pipe, (uint16_t)USB_DATA_ERR);
            break;
    }
}

volatile uint16_t *USBPhyHw::get_pipectr_reg(uint16_t pipe)
{
    if (pipe == USB_PIPE0) {
        return (volatile uint16_t *) & (USB_MX->DCPCTR);
    } else {
        return (volatile uint16_t *) & (USB_MX->PIPE_CTR[pipe - 1]);
    }
}

volatile uint16_t *USBPhyHw::get_pipetre_reg(uint16_t pipe)
{
    if ((pipe >= 1) && (pipe <= 5)) {
        return (volatile uint16_t *) & (USB_MX->PIPE_TR[pipe - 1].E);
    } else {
        return NULL;
    }
}

volatile uint16_t *USBPhyHw::get_pipetrn_reg(uint16_t pipe)
{
    if ((pipe >= 1) && (pipe <= 5)) {
        return (volatile uint16_t *) & (USB_MX->PIPE_TR[pipe - 1].N);
    } else {
        return NULL;
    }
}

uint16_t USBPhyHw::get_pid(uint16_t pipe)
{
    volatile uint16_t *p_reg;

    p_reg = get_pipectr_reg(pipe);
    return (uint16_t)(*p_reg & USB_PID);
}

void USBPhyHw::set_pid(uint16_t pipe, uint16_t new_pid)
{
    volatile uint16_t *p_reg;
    uint16_t old_pid;

    p_reg = get_pipectr_reg(pipe);
    old_pid = get_pid(pipe);

    switch (new_pid) {
        case USB_PID_STALL:
            if ((old_pid & USB_PID_BUF) == USB_PID_BUF) {
                *p_reg &= (~USB_PID);
                *p_reg |= USB_PID_STALL2;
            } else {
                *p_reg &= (~USB_PID);
                *p_reg |= new_pid;
            }
            break;
        case USB_PID_BUF:
            if (((old_pid & USB_PID_STALL) == USB_PID_STALL) ||
                    ((old_pid & USB_PID_STALL2) == USB_PID_STALL2)) {
                *p_reg &= (~USB_PID);
                *p_reg |= USB_PID_NAK;
            }
            *p_reg &= (~USB_PID);
            *p_reg |= new_pid;
            break;
        case USB_PID_NAK:
            if ((old_pid & USB_PID_STALL2) == USB_PID_STALL2) {
                *p_reg &= (~USB_PID);
                *p_reg |= USB_PID_STALL;
            }
            *p_reg &= (~USB_PID);
            *p_reg |= new_pid;

            {
                uint32_t timeout = 10000u;
                do {
                    cpu_delay_1us(1);
                    p_reg = get_pipectr_reg(pipe);
                    if (((*p_reg & USB_PBUSY) == 0u) || (timeout == 0u)) {
                        break;
                    }
                    timeout--;
                } while (1);
            }
            break;
        default:
            *p_reg &= (~USB_PID);
            *p_reg |= new_pid;
            break;
    }
}

void USBPhyHw::cpu_delay_1us(uint32_t time)
{
    R_BSP_SoftwareDelay((uint32_t)time, BSP_DELAY_UNITS_MICROSECONDS);
}

uint16_t USBPhyHw::EP2PIPE(usb_ep_t endpoint)
{
    for (uint16_t pipe = USB_MIN_PIPE_NO; pipe < PIPE_NUM; pipe++) {
        if (pipe2ep[pipe] == endpoint) {
            return pipe;
        }
    }
    return 0;
}

usb_ep_t USBPhyHw::PIPE2EP(uint16_t pipe)
{
    return pipe2ep[pipe];
}

void USBPhyHw::ctrl_end(uint16_t status)
{
    /* Interrupt disable */
    USB_MX->BEMPENB &= (uint16_t) ~(1 << USB_PIPE0);  /* Disable Empty Interrupt */
    USB_MX->BRDYENB &= (uint16_t) ~(1 << USB_PIPE0);  /* Disable Ready Interrupt */
    USB_MX->NRDYENB &= (uint16_t) ~(1 << USB_PIPE0);  /* Disable Not Ready Interrupt */

    if ((status == USB_DATA_ERR) || (status == USB_DATA_OVR)) {
        USB_DBG_INC(15);
        set_pid(USB_PIPE0, USB_PID_STALL);  /* Request error */
    } else {
        USB_MX->DCPCTR |= USB_CCPL;     /* Set CCPL bit */
    }
}

void USBPhyHw::data_end(uint16_t pipe, uint16_t status)
{
    volatile uint16_t *p_reg;

    /* Disable Interrupt */
    USB_MX->BRDYENB &= (uint16_t) ~(1 << pipe);      /* Disable Ready Interrupt */
    USB_MX->NRDYENB &= (uint16_t) ~(1 << pipe);      /* Disable Not Ready Interrupt */
    USB_MX->BEMPENB &= (uint16_t) ~(1 << pipe);      /* Disable Empty Interrupt */

    set_pid(pipe, USB_PID_NAK);                 /* Set NAK */

    /* Disable Transaction count */
    p_reg = get_pipetre_reg(pipe);
    if (p_reg != NULL) {
        *p_reg &= (~USB_TRENB);
        *p_reg |= USB_TRCLR;
    }

    if (pipe_ctrl[pipe].enable) {
        /* Check PIPE TYPE */
        USB_MX->PIPESEL = pipe;             /* Pipe select */
        if ((USB_MX->PIPECFG & USB_TYPFIELD) != USB_TYPFIELD_ISO) {
            /* Transfer information set */
            pipe_ctrl[pipe].enable = false;
            pipe_ctrl[pipe].status = status;
        } else if ((uint16_t)(USB_MX->PIPECFG & USB_DIRFIELD) == USB_DIR_P_IN) {
            /* ISO IN Transfer (restart) */
            pipe_ctrl[pipe].status = USB_DATA_WRITING;
        } else {
            /* ISO OUT Transfer (restart) */
            pipe_ctrl[pipe].status = USB_DATA_READING;
        }
    }
}

void USBPhyHw::forced_termination(uint16_t pipe, uint16_t status)
{
    volatile uint16_t *p_reg;

    /* Disable Interrupt */
    USB_MX->BRDYENB &= (uint16_t) ~(1 << pipe);      /* Disable Ready Interrupt */
    USB_MX->NRDYENB &= (uint16_t) ~(1 << pipe);      /* Disable Not Ready Interrupt */
    USB_MX->BEMPENB &= (uint16_t) ~(1 << pipe);      /* Disable Empty Interrupt */

    set_pid(pipe, USB_PID_NAK);                 /* Set NAK */

    /* Disable Transaction count */
    p_reg = get_pipetre_reg(pipe);
    if (p_reg != NULL) {
        *p_reg &= (~USB_TRENB);
        *p_reg |= USB_TRCLR;
    }

    /* Deselect the pipe from the CFIFO port */
    if ((USB_MX->CFIFOSEL & USB_CURPIPE) == pipe) {
        chg_curpipe(USB_PIPE0, USB_ISEL_READ);
    }

    p_reg = get_pipectr_reg(pipe);
    /* Buffer Clear */
    *p_reg |= USB_ACLRM;
    *p_reg &= (uint16_t) ~USB_ACLRM;

    pipe_ctrl[pipe].enable = false;
    pipe_ctrl[pipe].status  = status;
}

#endif /* DEVICE_USBDEVICE */
