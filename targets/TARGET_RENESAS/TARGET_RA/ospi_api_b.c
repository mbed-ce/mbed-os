/* mbed Microcontroller Library
 * Copyright (c) 2026 ARM Limited
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#if DEVICE_OSPI

#include "ospi_api.h"
#include "ospi_xip.h"
#include "pinmap.h"
#include "PeripheralPins.h"
#include "objects.h"
#include "cmsis.h"
#include "platform/mbed_critical.h"
#include "hal_data.h"
#include "bsp_api.h"
#include "r_ospi_b.h"

#include <string.h>

/* OSPI HAL implementation for the Renesas OSPI_B (xSPI master) peripheral,
 * built on the FSP r_ospi_b driver. It is shared by every target whose MCU
 * integrates an OSPI_B controller (RA8M1, ...) and selected through
 * MBED_RA_OSPI_HAL_SOURCE in ../CMakeLists.txt; the targets with the older
 * xSPI OSPI peripheral use ospi_api.c instead.
 *
 * The memory mapping has to follow what PeripheralNames.h and the BSP
 * feature header of the MCU publish: the flash sits on OSPI_B unit 0,
 * chip select 1, memory mapped at BSP_FEATURE_OSPI_B_DEVICE_1_START_ADDRESS
 * (0x90000000 on the EK-RA8M1). Chip select 0 is unused. The board has to
 * provide the DMAC instance g_transfer3 (hal_data) used for page programs.
 *
 * The controller decodes the protocol modes of LIOCFGCSn.PRTMD (hardware
 * manual section 37.2.1.7); the mbed OSPI HAL bus widths are mapped onto
 * them: all-single / dual / quad SDR frames (1S-1S-1S, 1S-2S-2S,
 * 2S-2S-2S, 1S-4S-4S, 4S-4S-4S) and all-octal DTR frames (8D-8D-8D,
 * xSPI profile 1.0). Other combinations, among them 8S-8S-8S and frames
 * mixing SDR and DTR phases, are not decoded by the hardware and are
 * rejected.
 *
 * The three kinds of traffic the upper layers issue:
 *
 *   - Control frames with up to 8 data bytes (ID, status and
 *     configuration register access, WREN, erases, resets): manual
 *     commands (CDBUF/CDCTL0), one command per frame.
 *   - Page programs: memory mapped writes to the window, one
 *     controller frame (at most 64 bytes) per R_OSPI_B_Write call,
 *     with interrupts masked for the write (see below). The command
 *     set of the active protocol is updated with the requested program
 *     opcode first; R_OSPI_B_Write then issues WREN and the program
 *     command. The frames follow the ECC word, which an ECC flash can
 *     program only once between erases.
 *   - Bulk data reads (memory, SFDP): memory mapped reads. The
 *     memory mapped read command, latency and address length are
 *     rewritten from the requested frame, R_OSPI_B_SpiProtocolSet
 *     applies them, and the data is memcpy-ed from the window.
 *
 * When the controller is opened the device is reset, so that a warm MCU
 * reset does not find it in the mode a previous firmware left it in.
 *
 * The device commands the FSP driver needs on its own (write enable and
 * status read, used inside R_OSPI_B_Write) are not hard coded for a
 * particular flash: the command set of each protocol remembers the last
 * WREN and status read frame the upper layer sent in that protocol, and
 * defaults to the common SPI NOR opcodes (06h, 05h) until then.
 *
 * DTR frames follow JEDEC xSPI profile 1.0 as the device expects them:
 * a 16 bit opcode (the mbed instruction byte repeated), a 32 bit address
 * field in every frame that has a data phase (a dummy one for commands
 * that take no address), data in byte pairs, and a fixed latency of 4
 * clocks before the data of a register class read. Every frame starts
 * at an even address and carries an even number of bytes.
 *
 * The window is only accessed in a DTR protocol once a status read went
 * through (ospi_prv_device_answers()): a device that does not take part
 * in the protocol lets the data strobe time out, which the controller
 * reports as a status flag for a manual command, but as a slave bus
 * error - a fault of the CPU - for a memory mapped access.
 *
 * The window stays mapped while the controller is open, and the flash may
 * be read through it directly as well: by the CPU, which caches it (the
 * region is cacheable Normal memory, but execute-never, in the MPU setup
 * of mbed: code in the window needs mbed_mpu_manager_lock_ram_execution()),
 * and by other bus masters such as the DMAC. After a program or an erase
 * the HAL therefore drops what the controller buffers and the CPU caches
 * hold of the changed range (ospi_prv_window_programmed(),
 * ospi_prv_window_erased()), so that such readers see the new content
 * without maintenance of their own. The reads of the HAL itself are
 * plain loads from the window too: the CPU reads it through its D-cache,
 * whose 32 byte line fills are served whatever the alignment of the copy.
 *
 * A reader that bypasses the D-cache (the DMAC) gets its accesses as it
 * issues them, and in 8D-8D-8D the controller moves data in byte pairs:
 * such a reader has to use units of 16 bits or more and even addresses
 * (byte wide accesses to odd addresses are not supported, hardware manual
 * 37.4.5), and 8 byte units of the DMAC return wrong data after the first
 * 16 bytes.
 *
 * While the device programs or erases it answers no array read: a read of
 * the window that reaches the controller then waits about 1.5 us for the
 * data strobe and ends in a slave bus error (INTS.DSTOCS, BUSERRCH). For
 * the CPU that is a BusFault (a HardFault from an interrupt with
 * interrupts masked, as mbed's Ticker callbacks run), and a DMAC transfer
 * that runs into it never ends. Nothing else suffers: manual frames go on,
 * and the window answers again as soon as the device is ready. Code that
 * reads the window has to keep away from it while the block device
 * programs or erases. The one case that does disturb the device operation
 * is a read that arrives while the data of a program frame is written
 * (the few microseconds of the DMAC transfer): the combination function
 * of the controller sends what it has as soon as it sees a read
 * transaction (hardware manual 37.3.3.3), which cuts the frame. Interrupts
 * are kept out of that time (the write takes about 12 us a frame); a frame
 * that another bus master cut all the same is reported: the rest of it is
 * pushed out, and the flash is compared with the data at the end of the
 * program.
 *
 * On the EK-RA8M1 (timed with the cycle counter of the CPU): at OM_SCLK
 * 40 MHz a frame takes 0.5 to 1.2 us and the CPU reads about 27 MB/s from
 * the flash (250 MB/s once the lines are in its D-cache), the DMAC 20 MB/s
 * with 4 byte units; the memory mapping of the boot reads 51 MB/s at
 * OM_SCLK 80 MHz (800 MB/s from the D-cache).
 *
 * OM_DQS sampling in DTR modes is tuned by the automatic calibration of
 * the controller, which compares the data read from a fixed flash offset
 * (0x2000) with a fixed 16 byte preamble pattern. The memory mapping of
 * the boot below makes sure the pattern is there: it is programmed when
 * the 4 KB erase unit at that offset is blank, and nothing is written
 * when the erase unit holds other data (the flash is then mapped in SPI
 * mode). Users of this HAL have to make sure of the pattern themselves
 * before they select a DTR protocol.
 *
 * Memory mapped from boot (ospi_xip.h): a board whose OSPI_B flash holds
 * read-only data calls ospi_xip_boot_map() from its BSP initialization
 * with the pins of the flash. The device, which has to be an Infineon
 * SEMPER Octal flash (S28HL-T, S28HS-T, as fitted on the Renesas RA8 EKs)
 * wired to a RESET# line (OSPI_FLASH_RESET), is switched to its 8D-8D-8D
 * mode and left memory mapped at the fastest clock at which the
 * controller samples the data strobe with a margin; without the
 * calibration pattern, or when the calibration or the verification of the
 * DTR mode fails, it is mapped in 1S-1S-1S. While the mapping is in place
 * the controller answers reads to the window only, so that neither the CPU
 * nor another bus master can program the flash by accident. A user of this
 * HAL takes the bus over with ospi_init(): the controller is closed and
 * opened again, the device is reset, and the window answers writes again;
 * when the last user releases the bus with ospi_free(), the mapping is
 * established again.
 *
 * The bus clock is OM_SCLK = OCTACLK / 2; the requested frequency is
 * rounded down to the closest divider of the OCTACLK source.
 */

/* Data strobe calibration preamble pattern (Renesas EK-RA8M1 OSPI_B example), the same the FSP driver
 * compares with (OSPI_B_PRV_AUTOCALIBRATION_PREAMBLE_PATTERN_n in r_ospi_b.c). The 16 bytes have to be
 * stored at OSPI_B_CALIBRATION_OFFSET in the flash; the controller reads them through the memory mapped
 * window when it calibrates a DTR mode. */
static const uint32_t ospi_prv_calibration_pattern[4] = {0xFFFF0000U, 0x000800FFU, 0x00FFF700U, 0xF700F708U};
#define OSPI_B_CALIBRATION_OFFSET          (0x2000U)
#define OSPI_B_CALIBRATION_BYTES           (16U)
#define OSPI_B_CALIBRATION_UNIT            (4096U) /* erase unit holding the pattern: a 4 KB sub-sector at the bottom of the SEMPER array */

#define OSPI_B_PRV_XIP_BASE         ((uint32_t) BSP_FEATURE_OSPI_B_DEVICE_1_START_ADDRESS)
#define OSPI_B_PRV_CHANNEL          (OSPI_B_DEVICE_NUMBER_1)
#define OSPI_B_PRV_PAGE_SIZE        (256U)
#define OSPI_B_PRV_WRITE_FRAME      (2U * (OSPI_B_CFG_COMBINATION_FUNCTION + 1U)) /* memory write combination size */
#define OSPI_B_PRV_ECC_BYTES        (16U)   /* bytes an ECC flash programs in one operation */
#define OSPI_B_PRV_READY_LOOPS      (100000U) /* status polls to wait for a program */
#define OSPI_B_PRV_EMPTY_LOOPS       (1000U)   /* polls for the write buffer to empty after a frame */
#define OSPI_B_PRV_LEFTOVER_LOOPS    (20000U)  /* polls for the rest of a cut frame to leave the buffer */
#define OSPI_B_PRV_DIRECT_MAX       (8U)    /* CDD0BUF/CDD1BUF hold 64 bits        */
#define OSPI_B_PRV_OPI_REG_DUMMY    (4U)    /* profile 1.0 register access latency */
#define OSPI_B_PRV_OPI_ADDR_BYTES   (4U)    /* profile 1.0 address field length    */
#define OSPI_B_PRV_MAX_OCTACLK_HZ   (200000000U)
#define OSPI_B_PRV_XIP_SPI_HZ       (40000000U) /* bus clock of the SPI mode frames of the memory mapping */
/* Bus clocks (OM_SCLK) the memory mapping asks for, from the fastest on down: the divider makes the
 * largest clock not above each of them. The faster the clock, the narrower the window within which the
 * controller can sample the data strobe (below): a clock whose window leaves no margin is skipped. */
#define OSPI_B_PRV_XIP_SCK_CEILINGS {100000000U, 80000000U, 66666667U, 60000000U, 48000000U, 40000000U, 33333333U, 25000000U}
#define OSPI_B_PRV_DS_CELLS          (31U)  /* delay cells on the data strobe (WRAPCFG.DSSFTCSn) */
#define OSPI_B_PRV_DS_MARGIN         (2U)   /* cells the sampling delay has to be inside the window, on both ends */
#define OSPI_B_PRV_XIP_SAMPLE_BYTES (64U)       /* bytes sampled at two places of the array to check the DTR mode against */
#define OSPI_B_PRV_INTS_ERRORS        ((0x3UL << R_XSPI0_INTS_DSTOCS_Pos) | (0x3UL << R_XSPI0_INTS_BUSERRCH_Pos) | \
                                       (0x3UL << R_XSPI0_INTS_BRGOFCH_Pos) | (0x3UL << R_XSPI0_INTS_BRGUFCH_Pos))

/* Infineon SEMPER Octal flash (S28HL-T, S28HS-T): its JEDEC ID, the volatile configuration registers the
 * memory mapping of the boot writes, and their values as the Renesas EK-RA8M1 OSPI_B example sets them. The
 * registers are volatile: a reset returns them to their defaults, 3 byte addresses and SPI mode. */
#define OSPI_B_PRV_SEMPER_ID_S28HL      (0x0F1A5A34U)
#define OSPI_B_PRV_SEMPER_ID_S28HS      (0x0F1A5B34U)
#define OSPI_B_PRV_SEMPER_CFR2V         (0x00800003U) /* address length, read latency of the memory array   */
#define OSPI_B_PRV_SEMPER_CFR3V         (0x00800004U) /* read latency of the registers                      */
#define OSPI_B_PRV_SEMPER_CFR5V         (0x00800006U) /* interface mode                                     */
#define OSPI_B_PRV_SEMPER_CFR2V_VALUE   (0x83U)       /* 4 byte addresses, 10 clock read latency in 8D-8D-8D */
#define OSPI_B_PRV_SEMPER_CFR3V_VALUE   (0x40U)       /* 4 clock read latency of the registers in 8D-8D-8D   */
#define OSPI_B_PRV_SEMPER_CFR5V_OPI     (0x43U)       /* 8D-8D-8D                                           */
#define OSPI_B_PRV_SEMPER_INST_RDSR1    (0x05U)
#define OSPI_B_PRV_SEMPER_INST_WREN     (0x06U)
#define OSPI_B_PRV_SEMPER_INST_RDID     (0x9FU)
#define OSPI_B_PRV_SEMPER_INST_RDAR     (0x65U)
#define OSPI_B_PRV_SEMPER_INST_WRAR     (0x71U)
#define OSPI_B_PRV_SEMPER_SR1_WIP       (0x01U)
#define OSPI_B_PRV_SEMPER_SR1_WEL       (0x02U)
#define OSPI_B_PRV_SEMPER_RDAR_LATENCY (1U)          /* clocks between the address and the data of a register read in SPI mode, once CFR3V is written */

/* Renesas EK-RA8M1 OSPI_B example timing values. */
static const ospi_b_timing_setting_t ospi_b_timing_settings =
{
    .command_to_command_interval = OSPI_B_COMMAND_INTERVAL_CLOCKS_2,
    .cs_pullup_lag               = OSPI_B_COMMAND_CS_PULLUP_CLOCKS_NO_EXTENSION,
    .cs_pulldown_lead            = OSPI_B_COMMAND_CS_PULLDOWN_CLOCKS_NO_EXTENSION,
    .sdr_drive_timing            = OSPI_B_SDR_DRIVE_TIMING_BEFORE_CK,
    .sdr_sampling_edge           = OSPI_B_CK_EDGE_FALLING,
    .sdr_sampling_delay          = OSPI_B_SDR_SAMPLING_DELAY_NONE,
    .ddr_sampling_extension      = OSPI_B_DDR_SAMPLING_EXTENSION_NONE,
};

/* Phase encodings of LIOCFGCSn.PRTMD[9:0] (hardware manual 37.2.1.7):
 * command | address << 3 | data << 6. The code of the data phase carries
 * the data strobe flag (8) and the DDR flag (4) above the width code. */
#define OSPI_B_PRV_PHASE_1S          (0U)
#define OSPI_B_PRV_PHASE_2S          (1U)
#define OSPI_B_PRV_PHASE_4S          (2U)
#define OSPI_B_PRV_PHASE_8D          (7U)
#define OSPI_B_PRV_PHASE_8D_DATA     (0xFU)
#define OSPI_B_PRV_PROTOCOL(cmd, addr, data) \
    ((spi_flash_protocol_t) ((cmd) | ((addr) << 3) | ((data) << 6)))

static const spi_flash_erase_command_t ospi_b_erase_commands_sdr[] =
{
    { .command = 0x20, .size = 4096 },
    { .command = 0x52, .size = 32768 },
    { .command = 0xD8, .size = 65536 },
    { .command = 0x60, .size = SPI_FLASH_ERASE_SIZE_CHIP_ERASE },
};

static const ospi_b_table_t ospi_b_erase_table_sdr =
{
    .p_table = (void *) ospi_b_erase_commands_sdr,
    .length = sizeof(ospi_b_erase_commands_sdr) / sizeof(ospi_b_erase_commands_sdr[0]),
};

static const spi_flash_erase_command_t ospi_b_erase_commands_dtr[] =
{
    { .command = 0x2121, .size = 4096 },
    { .command = 0x5252, .size = 32768 },
    { .command = 0xDCDC, .size = 65536 },
    { .command = 0x6060, .size = SPI_FLASH_ERASE_SIZE_CHIP_ERASE },
};

static const ospi_b_table_t ospi_b_erase_table_dtr =
{
    .p_table = (void *) ospi_b_erase_commands_dtr,
    .length = sizeof(ospi_b_erase_commands_dtr) / sizeof(ospi_b_erase_commands_dtr[0]),
};

/* Command sets, one per decodable protocol. The memory mapped read and
 * program commands and the write enable / status read frames are
 * rewritten from what the upper layer issues (see ospi_prv_note_*); the
 * values below are the common SPI NOR opcodes, used until then. */
#define OSPI_B_PRV_CMD_SET(protocol_value, format, command_bytes_value, status_addressed, \
                          read_command_value, erase_table)                                  \
    {                                                                                             \
        .protocol                = (protocol_value),                                              \
        .frame_format            = (format),                                                      \
        .latency_mode            = OSPI_B_LATENCY_MODE_FIXED,                                     \
        .command_bytes           = (ospi_b_command_bytes_t) (command_bytes_value),              \
        .address_bytes           = SPI_FLASH_ADDRESS_BYTES_4,                                     \
        .read_command            = (read_command_value),                                          \
        .program_command         = (uint16_t) ((command_bytes_value) == 1 ? 0x02 : 0x1212),      \
        .write_enable_command    = (uint16_t) ((command_bytes_value) == 1 ? 0x06 : 0x0606),      \
        .status_command          = (uint16_t) ((command_bytes_value) == 1 ? 0x05 : 0x0505),      \
        .row_load_command        = 0,                                                             \
        .row_store_command       = 0,                                                             \
        .read_dummy_cycles       = (uint8_t) ((command_bytes_value) == 1 ? 0 : 10),              \
        .program_dummy_cycles    = 0,                                                             \
        .status_dummy_cycles     = (uint8_t) ((command_bytes_value) == 1 ? 0 : OSPI_B_PRV_OPI_REG_DUMMY), \
        .row_load_dummy_cycles   = 0,                                                             \
        .row_store_dummy_cycles  = 0,                                                             \
        .address_msb_mask        = 0xF0,                                                          \
        .status_needs_address    = (status_addressed),                                            \
        .status_address         = 0,                                                              \
        .status_address_bytes   = (status_addressed) ? SPI_FLASH_ADDRESS_BYTES_4 : SPI_FLASH_ADDRESS_BYTES_1, \
        .p_erase_commands        = (erase_table),                                                 \
    }

#define OSPI_B_PRV_CMD_SET_SDR(protocol_value, read_command_value)                             \
    OSPI_B_PRV_CMD_SET(protocol_value, OSPI_B_FRAME_FORMAT_STANDARD, OSPI_B_COMMAND_BYTES_1,    \
                       false, (read_command_value), &ospi_b_erase_table_sdr)
#define OSPI_B_PRV_CMD_SET_DTR(protocol_value)                                                 \
    OSPI_B_PRV_CMD_SET(protocol_value, OSPI_B_FRAME_FORMAT_XSPI_PROFILE_1, OSPI_B_COMMAND_BYTES_2, \
                       true, 0xEEEE, &ospi_b_erase_table_dtr)

static ospi_b_xspi_command_set_t ospi_b_command_sets[] =
{
    OSPI_B_PRV_CMD_SET_SDR(SPI_FLASH_PROTOCOL_1S_1S_1S, 0x03),
    OSPI_B_PRV_CMD_SET_SDR(SPI_FLASH_PROTOCOL_1S_2S_2S, 0xBB),
    OSPI_B_PRV_CMD_SET_SDR(SPI_FLASH_PROTOCOL_2S_2S_2S, 0xBB),
    OSPI_B_PRV_CMD_SET_SDR(SPI_FLASH_PROTOCOL_1S_4S_4S, 0xEB),
    OSPI_B_PRV_CMD_SET_SDR(SPI_FLASH_PROTOCOL_4S_4S_4S, 0xEB),
    OSPI_B_PRV_CMD_SET_DTR(SPI_FLASH_PROTOCOL_8D_8D_8D),
};

static const ospi_b_table_t ospi_b_command_table =
{
    .p_table = (void *) ospi_b_command_sets,
    .length = sizeof(ospi_b_command_sets) / sizeof(ospi_b_command_sets[0]),
};

static ospi_b_extended_cfg_t ospi_b_extended_cfg =
{
    .ospi_b_unit                             = 0,
    .channel                                 = OSPI_B_PRV_CHANNEL,
    .p_timing_settings                       = &ospi_b_timing_settings,
    .p_xspi_command_set                      = &ospi_b_command_table,
    /* 0 lets the FSP driver run the automatic calibration whenever a DTR
     * protocol is selected; the calibrated value is latched here afterwards. */
    .data_latch_delay_clocks                 = OSPI_B_DS_TIMING_DELAY_NONE,
    .p_autocalibration_preamble_pattern_addr = (uint8_t *) (OSPI_B_PRV_XIP_BASE + OSPI_B_CALIBRATION_OFFSET),
    .p_lower_lvl_transfer                    = &g_transfer3,
};

static spi_flash_cfg_t ospi_b_flash_cfg =
{
    .spi_protocol                = SPI_FLASH_PROTOCOL_1S_1S_1S,
    .read_mode                   = SPI_FLASH_READ_MODE_STANDARD,   /* Unused by OSPI_B */
    .address_bytes               = SPI_FLASH_ADDRESS_BYTES_4,
    .dummy_clocks                = SPI_FLASH_DUMMY_CLOCKS_DEFAULT,  /* Unused by OSPI_B */
    .page_program_address_lines  = (spi_flash_data_lines_t) 0U,    /* Unused by OSPI_B */
    .write_status_bit            = 0,
    .write_enable_bit            = 1,
    .page_size_bytes             = OSPI_B_PRV_PAGE_SIZE,
    .page_program_command        = 0,   /* OSPI_B uses the command sets. */
    .write_enable_command        = 0,
    .status_command              = 0,
    .read_command                = 0,
    .xip_enter_command           = 0,
    .xip_exit_command            = 0,
    .erase_command_list_length   = ospi_b_erase_table_sdr.length,
    .p_erase_command_list        = ospi_b_erase_commands_sdr,
    .p_extend                    = &ospi_b_extended_cfg,
};

/* The controller is shared by every ospi_t object (single flash device). */
static ospi_b_instance_ctrl_t ospi_ctrl;
static bool ospi_open;
static uint32_t ospi_users;
static uint32_t ospi_sck_hz;        /* bus clock currently applied */

/* Memory mapped settings currently applied to the controller, so that the
 * registers are only rewritten (and the bus quiesced) when a frame differs
 * from the previous one. */
static spi_flash_protocol_t ospi_selected_protocol;
static uint16_t ospi_selected_read_command;
static uint8_t ospi_selected_read_dummy;
static uint8_t ospi_selected_address_bytes;
static uint16_t ospi_selected_program_command;
static uint8_t ospi_selected_program_dummy;

static bool ospi_dtr_usable;       /* cleared when the calibration failed */

/* The memory mapping of the boot (ospi_xip.h): the pins the board asked
 * for, whether it is to be in place whenever no user of the HAL holds the
 * controller, and how the window answers at present. */
static ospi_pinmap_t ospi_prv_xip_pinmap;
static bool ospi_prv_xip_requested;
static ospi_xip_mode_t ospi_prv_xip_mode;

static ospi_status_t ospi_prv_xip_map(void);

/* ---------------------------------------------------------------- helpers */

/* ospi_address_size_t is an enum (index), not a bit count. */
static uint8_t ospi_prv_address_bytes(ospi_address_size_t size)
{
    switch (size) {
        case OSPI_CFG_ADDR_SIZE_8:
            return 1;
        case OSPI_CFG_ADDR_SIZE_16:
            return 2;
        case OSPI_CFG_ADDR_SIZE_24:
            return 3;
        default:
            return 4;
    }
}

static bool ospi_prv_is_dtr(spi_flash_protocol_t protocol)
{
    return protocol == SPI_FLASH_PROTOCOL_8D_8D_8D;
}

static ospi_b_xspi_command_set_t *ospi_prv_command_set(spi_flash_protocol_t protocol)
{
    for (unsigned int i = 0; i < ospi_b_command_table.length; i++) {
        if (ospi_b_command_sets[i].protocol == protocol) {
            return &ospi_b_command_sets[i];
        }
    }
    return NULL;
}

static uint32_t ospi_prv_phase_code(ospi_bus_width_t width, bool data_phase)
{
    switch (width) {
        case OSPI_CFG_BUS_SINGLE:
            return OSPI_B_PRV_PHASE_1S;
        case OSPI_CFG_BUS_DUAL:
            return OSPI_B_PRV_PHASE_2S;
        case OSPI_CFG_BUS_QUAD:
            return OSPI_B_PRV_PHASE_4S;
        case OSPI_CFG_BUS_OCTA_DTR:
            return data_phase ? OSPI_B_PRV_PHASE_8D_DATA : OSPI_B_PRV_PHASE_8D;
        /* OSPI_CFG_BUS_OCTA (8S-8S-8S) and any frame mixing SDR and DTR
         * phases are not decoded by the hardware: fall through. */
        default:
            return 0xFFFFFFFFU;
    }
}

/* Map the per-phase bus widths of a frame onto a protocol mode. Phases that
 * are not transmitted take the width of the instruction phase. */
static ospi_status_t ospi_prv_map_protocol(const ospi_command_t *command, spi_flash_protocol_t *protocol)
{
    if (command->instruction.disabled) {
        /* Memory mapped read without a command (XIP mode) is not supported. */
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    uint32_t inst = ospi_prv_phase_code(command->instruction.bus_width, false);
    uint32_t addr = command->address.disabled ? inst : ospi_prv_phase_code(command->address.bus_width, false);
    uint32_t data = ospi_prv_phase_code(command->data.bus_width, true);

    if ((0xFFFFFFFFU == inst) || (0xFFFFFFFFU == addr) || (0xFFFFFFFFU == data)) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    *protocol = OSPI_B_PRV_PROTOCOL(inst, addr, data);
    if (NULL == ospi_prv_command_set(*protocol)) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }
    return OSPI_STATUS_OK;
}

/* Opcode as the device expects it in the protocol: two bytes, the opcode
 * repeated, in xSPI profile 1.0 frames; one byte otherwise. Instruction
 * values already carrying a second byte pass through unchanged. */
static uint16_t ospi_prv_opcode(spi_flash_protocol_t protocol, uint32_t instruction)
{
    if (!ospi_prv_is_dtr(protocol)) {
        return (uint16_t) (instruction & 0xFFU);
    }
    if (instruction > 0xFFU) {
        return (uint16_t) instruction;
    }
    return (uint16_t) ((instruction << 8) | (instruction & 0xFFU));
}

/* The upper layer counts dummy clocks in transfer units (bits per line),
 * the latency registers count OM_SCLK cycles: two per cycle in DTR modes. */
static uint8_t ospi_prv_dummy_cycles(spi_flash_protocol_t protocol, uint8_t frame_dummy_count)
{
    if (ospi_prv_is_dtr(protocol)) {
        return (uint8_t) (frame_dummy_count >> 1);
    }
    return frame_dummy_count;
}

/* Let the memory mapped engine settle before registers are rewritten: no
 * write data pending in the bridge, no memory access in progress, and
 * drop whatever the prefetch buffer still holds (the data may be stale
 * after a program or erase, and a prefetch fetch must not run while the
 * read command is being changed). */
static void ospi_prv_quiesce(void)
{
    R_XSPI0_Type *p_reg = ospi_ctrl.p_reg;

    FSP_HARDWARE_REGISTER_WAIT((p_reg->COMSTT &
                              ((0x3UL << R_XSPI0_COMSTT_MEMACCCH_Pos) | (0x3UL << R_XSPI0_COMSTT_WRBUFNECH_Pos))), 0UL);
    p_reg->BMCTL1 = (0x3UL << R_XSPI0_BMCTL1_PBUFCLRCH_Pos);
}

/* Drop the lines the CPU caches hold of a range of the window: the CPU
 * caches the window (Normal memory), and so does its instruction cache
 * when code lives in the flash. */
static void ospi_prv_drop_cached(uint32_t address, uint32_t length)
{
    volatile void *window = (volatile void *) (OSPI_B_PRV_XIP_BASE + address);

    SCB_InvalidateDCache_by_Addr(window, (int32_t) length);
    SCB_InvalidateICache_by_Addr(window, (int32_t) length);
}

/* A program went through: the window holds new data from address on. What
 * the prefetch buffer of the controller holds is older than the flash now,
 * and so are the lines the CPU cached: both are dropped for the readers
 * that do not come through ospi_read() (a direct read through the window,
 * another bus master). */
static void ospi_prv_window_programmed(uint32_t address, uint32_t length)
{
    ospi_prv_quiesce();
    ospi_prv_drop_cached(address, length);
}

/* An erase went through: its unit is not known here, so everything the
 * buffers and the caches hold of the window is dropped. */
static void ospi_prv_window_erased(void)
{
    ospi_prv_quiesce();
    SCB_CleanInvalidateDCache();
    SCB_InvalidateICache();
}

/* Whether a command only frame erased: it carries an address (the erases
 * the upper layers issue), or the opcode of a chip erase. */
static bool ospi_prv_is_erase(spi_flash_protocol_t protocol, const ospi_command_t *command)
{
    if (!command->address.disabled) {
        return true;
    }
    uint32_t opcode = ospi_prv_opcode(protocol, command->instruction.value);
    return (0x60U == opcode) || (0xC7U == opcode) || (0x6060U == opcode) || (0xC7C7U == opcode);
}

/* Select a protocol: quiesce the bus, then let FSP apply the protocol mode
 * and the command set. Selecting a DTR protocol runs the OM_DQS automatic
 * calibration (once; the calibrated delay is latched). */
static ospi_status_t ospi_prv_select(spi_flash_protocol_t protocol)
{
    R_XSPI0_Type *p_reg = ospi_ctrl.p_reg;

    if (ospi_selected_protocol != protocol) {
        ospi_prv_quiesce();
        fsp_err_t err = R_OSPI_B_SpiProtocolSet(&ospi_ctrl, protocol);
        if (FSP_SUCCESS != err) {
            /* The protocol mode and command set registers were written
             * before the calibration ran: put the previous protocol back so
             * that the bus keeps working. */
            if (FSP_ERR_CALIBRATE_FAILED == err) {
                /* The preamble pattern is missing or unreadable: never
                 * touch the bus in this mode again. */
                ospi_dtr_usable = false;
            }
            (void) R_OSPI_B_SpiProtocolSet(&ospi_ctrl, ospi_selected_protocol);
            return OSPI_STATUS_ERROR;
        }

        if (ospi_prv_is_dtr(protocol)) {
            uint32_t shift = (OSPI_B_DEVICE_NUMBER_0 == ospi_ctrl.channel) ?
                             ((p_reg->WRAPCFG & R_XSPI0_WRAPCFG_DSSFTCS0_Msk) >> R_XSPI0_WRAPCFG_DSSFTCS0_Pos) :
                             ((p_reg->WRAPCFG & R_XSPI0_WRAPCFG_DSSFTCS1_Msk) >> R_XSPI0_WRAPCFG_DSSFTCS1_Pos);
            if (0U != shift) {
                /* Reuse the calibrated value: later selections skip the calibration. */
                ospi_b_extended_cfg.data_latch_delay_clocks = (ospi_b_ds_timing_delay_t) shift;
            }
        }
        ospi_selected_protocol = protocol;
    }
    return OSPI_STATUS_OK;
}

/* One manual command transaction, up to 8 data bytes (little-endian in
 * CDD0BUF/CDD1BUF: the first byte on the wire is the least significant
 * byte). The frame inherits the protocol mode currently selected, so the
 * protocol is selected first. Error interrupt sources raised by the
 * transaction are reported. */
static ospi_status_t ospi_prv_direct(spi_flash_protocol_t protocol, uint16_t command, uint8_t command_length,
                                     uint32_t address, uint8_t address_length, uint64_t *data,
                                     uint8_t data_length, uint8_t dummy_cycles,
                                     spi_flash_direct_transfer_dir_t direction)
{
    ospi_status_t status = ospi_prv_select(protocol);
    if (OSPI_STATUS_OK != status) {
        return status;
    }

    R_XSPI0_Type *p_reg = ospi_ctrl.p_reg;

    uint32_t cdt = (((uint32_t) command_length << R_XSPI0_CDBUF_CDT_CMDSIZE_Pos) & R_XSPI0_CDBUF_CDT_CMDSIZE_Msk) |
                   (((uint32_t) address_length << R_XSPI0_CDBUF_CDT_ADDSIZE_Pos) & R_XSPI0_CDBUF_CDT_ADDSIZE_Msk) |
                   (((uint32_t) data_length << R_XSPI0_CDBUF_CDT_DATASIZE_Pos) & R_XSPI0_CDBUF_CDT_DATASIZE_Msk) |
                   (((uint32_t) dummy_cycles << R_XSPI0_CDBUF_CDT_LATE_Pos) & R_XSPI0_CDBUF_CDT_LATE_Msk) |
                   (((uint32_t) direction << R_XSPI0_CDBUF_CDT_TRTYPE_Pos) & R_XSPI0_CDBUF_CDT_TRTYPE_Msk);
    cdt |= (1U == command_length) ? ((uint32_t) command << 24) : ((uint32_t) command << 16);

    p_reg->CDCTL0 = (((uint32_t) ospi_ctrl.channel) << R_XSPI0_CDCTL0_CSSEL_Pos) & R_XSPI0_CDCTL0_CSSEL_Msk;
    FSP_HARDWARE_REGISTER_WAIT(p_reg->CDCTL0_b.TRREQ, 0U);

    /* Only statuses raised by this transaction are of interest here. */
    p_reg->INTC = p_reg->INTS;

    p_reg->CDBUF[0].CDT = cdt;
    p_reg->CDBUF[0].CDA = address;
    if ((NULL != data) && (SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE == direction)) {
        p_reg->CDBUF[0].CDD0 = (uint32_t) (*data & UINT32_MAX);
        if (data_length > sizeof(uint32_t)) {
            p_reg->CDBUF[0].CDD1 = (uint32_t) (*data >> 32);
        }
    }

    p_reg->CDCTL0_b.TRREQ = 1U;
    FSP_HARDWARE_REGISTER_WAIT(p_reg->CDCTL0_b.TRREQ, 0U);

    if ((NULL != data) && (SPI_FLASH_DIRECT_TRANSFER_DIR_READ == direction)) {
        *data = p_reg->CDBUF[0].CDD0;
        if (data_length > sizeof(uint32_t)) {
            *data |= ((uint64_t) p_reg->CDBUF[0].CDD1) << 32;
        }
    }

    uint32_t ints = p_reg->INTS;
    p_reg->INTC = ints;
    if (ints & OSPI_B_PRV_INTS_ERRORS) {
        return OSPI_STATUS_ERROR;
    }
    return OSPI_STATUS_OK;
}

/* Whether the device takes part in the DTR protocol selected: the status
 * read of the command set, sent as a manual command, raises no error
 * interrupt source. (The status read of the FSP driver clears the interrupt
 * flags, so it cannot tell.) */
static bool ospi_prv_device_answers(void)
{
    ospi_b_xspi_command_set_t *cs = ospi_prv_command_set(ospi_selected_protocol);
    uint64_t data = 0;

    return OSPI_STATUS_OK == ospi_prv_direct(ospi_selected_protocol, cs->status_command, 2U,
                                             cs->status_address, OSPI_B_PRV_OPI_ADDR_BYTES,
                                             &data, 2U, cs->status_dummy_cycles,
                                             SPI_FLASH_DIRECT_TRANSFER_DIR_READ);
}

static uint64_t ospi_prv_pack(const uint8_t *src, size_t length)
{
    uint64_t value = 0;
    for (size_t i = 0; i < length; i++) {
        value |= ((uint64_t) src[i]) << (8 * i);
    }
    return value;
}

static void ospi_prv_unpack(uint64_t value, uint8_t *dst, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        dst[i] = (uint8_t) (value >> (8 * i));
    }
}

/* Latency before the data of a DTR register class read is fixed by the
 * xSPI profile (the upper layer passes the memory read latency instead);
 * data written to a register follows the address without latency. */
static uint8_t ospi_prv_direct_dummy(spi_flash_protocol_t protocol, uint8_t frame_dummy_count, bool is_read)
{
    if (ospi_prv_is_dtr(protocol)) {
        return is_read ? OSPI_B_PRV_OPI_REG_DUMMY : 0U;
    }
    return frame_dummy_count;
}

/* Manual command with the framing the upper layer asked for. In DTR
 * protocols every field is a byte pair: the opcode is doubled, frames with
 * a data phase carry a 4 byte address (a dummy one when the command takes
 * no address), data is padded to an even count. */
static ospi_status_t ospi_prv_frame(spi_flash_protocol_t protocol, const ospi_command_t *command,
                                    uint64_t *data, uint8_t data_length,
                                    spi_flash_direct_transfer_dir_t direction)
{
    if (data_length > OSPI_B_PRV_DIRECT_MAX) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    bool dtr = ospi_prv_is_dtr(protocol);
    uint16_t opcode = ospi_prv_opcode(protocol, command->instruction.value);
    uint8_t command_length = dtr ? 2U : 1U;
    uint8_t address_length = 0U;
    uint32_t address = 0U;
    if (!command->address.disabled) {
        address_length = dtr ? OSPI_B_PRV_OPI_ADDR_BYTES : ospi_prv_address_bytes(command->address.size);
        address = command->address.value;
    } else if (dtr && (data_length > 0U)) {
        address_length = OSPI_B_PRV_OPI_ADDR_BYTES;
    }
    uint8_t dummy = ospi_prv_direct_dummy(protocol, command->dummy_count,
                                           (data_length > 0U) && (SPI_FLASH_DIRECT_TRANSFER_DIR_READ == direction));
    ospi_status_t status;

    if (!dtr) {
        /* An SDR frame switches the controller back to SPI: after a device
         * reset, which returns the device to SPI as well, DTR frames may be
         * attempted again. */
        ospi_dtr_usable = true;
        return ospi_prv_direct(protocol, opcode, command_length, address, address_length,
                              data, data_length, dummy, direction);
    }

    uint8_t wire_length = (uint8_t) ((data_length + 1U) & ~1U);
    uint64_t wire_data = 0;
    if ((SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE == direction) && (data_length > 0U) && (NULL != data)) {
        /* The pad byte follows the payload on the bus. 0xFF writes nothing
         * into the memory array; a command whose padding byte matters (a
         * register write) has to carry an even number of bytes itself. */
        wire_data = *data | (((uint64_t) 0xFFU) << (8 * data_length));
    }
    status = ospi_prv_direct(protocol, opcode, command_length, address, address_length,
                             (data_length > 0U) ? &wire_data : NULL, wire_length, dummy, direction);
    if ((OSPI_STATUS_OK == status) && (SPI_FLASH_DIRECT_TRANSFER_DIR_READ == direction) &&
            (data_length > 0U) && (NULL != data)) {
        *data = wire_data & ((((uint64_t) 1U) << (8 * data_length)) - 1U);
    }
    return status;
}

/* Update the command set of a protocol with the write enable frame the
 * upper layer just issued: R_OSPI_B_Write sends it on its own. */
static void ospi_prv_note_write_enable(spi_flash_protocol_t protocol, const ospi_command_t *command)
{
    if ((0x06 != command->instruction.value) || (!command->address.disabled)) {
        return;
    }
    ospi_b_xspi_command_set_t *cs = ospi_prv_command_set(protocol);
    cs->write_enable_command = ospi_prv_opcode(protocol, command->instruction.value);
}

/* Update the command set of a protocol with the status read frame the
 * upper layer just issued: R_OSPI_B_Write polls the WEL bit with it. */
static void ospi_prv_note_status_read(spi_flash_protocol_t protocol, const ospi_command_t *command)
{
    if (0x05 != command->instruction.value) {
        return;
    }
    ospi_b_xspi_command_set_t *cs = ospi_prv_command_set(protocol);
    bool dtr = ospi_prv_is_dtr(protocol);

    cs->status_command        = ospi_prv_opcode(protocol, command->instruction.value);
    cs->status_needs_address  = !command->address.disabled;
    cs->status_address       = command->address.disabled ? 0U : command->address.value;
    cs->status_address_bytes = dtr ? SPI_FLASH_ADDRESS_BYTES_4 :
                                  (spi_flash_address_bytes_t) (ospi_prv_address_bytes(command->address.size) - 1U);
    cs->status_dummy_cycles   = ospi_prv_direct_dummy(protocol, command->dummy_count, true);
}

/* Copy from the memory mapped window. Data cached by the CPU and by the
 * prefetch buffer may be stale after a program or an erase, so the
 * prefetch buffer is dropped and the lines of the window range are
 * invalidated first. The CPU reads the window through its D-cache (the
 * region is cacheable Normal memory): the loads are served by 32 byte
 * line fills however the copy is aligned, so the copy goes straight into
 * the buffer of the caller. */
static void ospi_prv_window_read(uint32_t address, void *data, size_t length)
{
    uintptr_t src = (uintptr_t) (OSPI_B_PRV_XIP_BASE + address);
    uintptr_t line = src & ~((uintptr_t) 31U);
    uintptr_t span = ((src + length + 31U) & ~((uintptr_t) 31U)) - line;

    ospi_prv_quiesce();
    SCB_InvalidateDCache_by_Addr((volatile void *) line, (int32_t) span);
    memcpy(data, (const void *) src, length);
}

/* Reset the device, which returns it to its default SPI mode: through its
 * RESET# line when the board wires it to OM_RESET (named OSPI_FLASH_RESET
 * in PinNames.h, driven by LIOCTL.RSTCS0), otherwise with the JESD216
 * sequence (enable reset 66h, reset 99h) in the protocol selected. */
static void ospi_prv_reset_device(void)
{
#ifdef OSPI_FLASH_RESET
    R_XSPI0_Type *p_reg = ospi_ctrl.p_reg;
    p_reg->LIOCTL_b.RSTCS0 = 0;
    R_BSP_SoftwareDelay(1000, BSP_DELAY_UNITS_MICROSECONDS);
    p_reg->LIOCTL_b.RSTCS0 = 1;
    R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MICROSECONDS);
#else
    ospi_command_t reset;
    memset(&reset, 0, sizeof(reset));
    reset.instruction.disabled = false;
    reset.address.disabled    = true;
    reset.alt.disabled        = true;
    reset.instruction.value   = 0x66;
    (void) ospi_prv_frame(ospi_selected_protocol, &reset, NULL, 0U, SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE);
    reset.instruction.value   = 0x99;
    (void) ospi_prv_frame(ospi_selected_protocol, &reset, NULL, 0U, SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE);
    R_BSP_SoftwareDelay(1000, BSP_DELAY_UNITS_MICROSECONDS);
#endif
}

/* Wait for the write buffer of the controller to empty, the data of a frame
 * having left for the device: whether it did within the polls given. */
static bool ospi_prv_write_buffer_empties(uint32_t polls)
{
    R_XSPI0_Type *p_reg = ospi_ctrl.p_reg;

    while ((p_reg->COMSTT & (0x3UL << R_XSPI0_COMSTT_WRBUFNECH_Pos)) && (polls > 0U)) {
        polls--;
    }
    return 0U == (p_reg->COMSTT & (0x3UL << R_XSPI0_COMSTT_WRBUFNECH_Pos));
}

/* Page program through the memory mapped window. The controller combines
 * memory mapped writes into frames of at most 64 bytes, and the device
 * clears its write enable latch as soon as a frame is programmed, while
 * R_OSPI_B_Write issues the write enable only once: every frame is
 * therefore issued by an R_OSPI_B_Write call of its own, after the previous
 * frame has been completed (a write enable issued while the device is busy
 * is ignored). The frames end on 64 byte boundaries: they then stay inside
 * a page and, a page being a multiple of the ECC word, keep every word in
 * one frame (an ECC flash refuses to program a word a second time and
 * stays busy until it is reset), and in DTR mode the device refuses a
 * frame that crosses a 256 byte boundary.
 * In a DTR protocol the frames in addition start at even addresses and
 * have an even length: the write is extended to even addresses on both
 * ends, the neighbours being written with 0xFF. Word boundaries are even,
 * so such a byte shares its ECC word with the first or last data byte.
 *
 * The data of a frame is written by the DMAC in about 8 us. A read
 * transaction of the system bus in that time makes the controller send
 * the part of the data it has (hardware manual 37.3.3.3): the device
 * programs that part and ignores the rest, as its write enable latch is
 * gone, and what was not sent stays in the write buffer. Interrupts are
 * masked for the write, so no interrupt reads the window then; for the
 * other bus masters the write buffer is checked, its rest pushed out, and
 * the flash compared with the data at the end. */
static ospi_status_t ospi_prv_window_program(bool dtr, const uint8_t *data, uint32_t address, size_t length)
{
    R_XSPI0_Type *p_reg = ospi_ctrl.p_reg;
    uint8_t gather[OSPI_B_PRV_WRITE_FRAME + 2U];
    uint32_t start = dtr ? (address & ~1U) : address;
    uint32_t end = address + (uint32_t) length;

    if (dtr && (0U != (end & 1U))) {
        end++;
    }

    while (start < end) {
        uint32_t limit = (0U != (start % OSPI_B_PRV_WRITE_FRAME)) ?
                         ((start | (OSPI_B_PRV_WRITE_FRAME - 1U)) + 1U) : (start + OSPI_B_PRV_WRITE_FRAME);
        uint32_t frame_end = (limit < end) ? limit : end;
        const uint8_t *source = data + (start - address);

        if (dtr && ((start < address) || (frame_end > (address + (uint32_t) length)))) {
            /* The frame covers an extending byte: gather it with the data. */
            for (uint32_t a = start; a < frame_end; a++) {
                gather[a - start] = ((a >= address) && (a < (address + (uint32_t) length))) ? data[a - address] : 0xFFU;
            }
            source = gather;
        }
        uint32_t chunk = frame_end - start;

        /* The DMAC reads the source from SRAM: push the CPU's cached data out. */
        uintptr_t line = (uintptr_t) source & ~((uintptr_t) 31U);
        uintptr_t span = (((uintptr_t) source + chunk + 31U) & ~((uintptr_t) 31U)) - line;
        SCB_CleanDCache_by_Addr((volatile void *) line, (int32_t) span);

        core_util_critical_section_enter();
        fsp_err_t err = R_OSPI_B_Write(&ospi_ctrl, source,
                                       (uint8_t *) (OSPI_B_PRV_XIP_BASE + start), (uint32_t) chunk);
        bool sent = (FSP_SUCCESS == err) && ospi_prv_write_buffer_empties(OSPI_B_PRV_EMPTY_LOOPS);
        core_util_critical_section_exit();
        if (FSP_SUCCESS != err) {
            return OSPI_STATUS_ERROR;
        }
        if (!sent && !ospi_prv_write_buffer_empties(1U)) {
            /* A read of another bus master cut the frame. What was not sent
             * is of no use to the device (which ignores it while it programs
             * the first part, and has cleared its write enable latch by the
             * time it is done), but left in the buffer it would go in front
             * of the data of the next frame: send it now, and give up when
             * it sticks. */
            p_reg->BMCTL1 = (0x3UL << R_XSPI0_BMCTL1_MWRPUSHCH_Pos);
            if (!ospi_prv_write_buffer_empties(OSPI_B_PRV_LEFTOVER_LOOPS)) {
                return OSPI_STATUS_ERROR;
            }
        }

        /* The write buffer flag does not cover the frame that is still on
         * the bus when the DMAC is done: let it finish before the device
         * is polled. */
        /* SDR frames take 8 clocks per byte, DTR frames 2 transfers (bytes)
         * per clock. */
        uint32_t clocks = dtr ? ((1U + OSPI_B_PRV_OPI_ADDR_BYTES + chunk + 1U) / 2U)
                              : (8U * (1U + OSPI_B_PRV_OPI_ADDR_BYTES + chunk));
        R_BSP_SoftwareDelay(((clocks * 1000000U) / ospi_sck_hz) + 100U, BSP_DELAY_UNITS_MICROSECONDS);

        /* Wait for the program to complete before the next write enable. */
        spi_flash_status_t status;
        uint32_t loops = OSPI_B_PRV_READY_LOOPS;
        do {
            R_OSPI_B_StatusGet(&ospi_ctrl, &status);
            if (!status.write_in_progress) {
                break;
            }
            if (0U == loops) {
                /* A device that refused the program stays busy until it is
                 * reset (an ECC flash does so when a word is programmed a
                 * second time). The reset also leaves the device in SPI
                 * mode: follow it with the controller and refuse DTR frames
                 * until an SDR frame was sent. */
                ospi_prv_reset_device();
                if (dtr) {
                    (void) R_OSPI_B_SpiProtocolSet(&ospi_ctrl, SPI_FLASH_PROTOCOL_1S_1S_1S);
                    ospi_selected_protocol = SPI_FLASH_PROTOCOL_1S_1S_1S;
                    ospi_dtr_usable = false;
                }
                return OSPI_STATUS_ERROR;
            }
            loops--;
        } while (true);

        start = frame_end;
    }

    /* The frames went through, or were cut: the flash has to hold the data. */
    ospi_prv_window_programmed(address, (uint32_t) length);
    if (0 != memcmp((const void *) (OSPI_B_PRV_XIP_BASE + address), data, length)) {
        return OSPI_STATUS_ERROR;
    }
    return OSPI_STATUS_OK;
}

/* ------------------------------------------------------------------- init */

/* OM_SCLK is OCTACLK / 2. Pick the divider that makes the largest clock
 * not above the request; if the request is below the slowest clock the
 * divider can make, use that. Returns the index of the divider. */
static unsigned int ospi_prv_divider_for(uint32_t hz)
{
    uint32_t source = R_BSP_SourceClockHzGet((fsp_priv_source_clock_t) BSP_CFG_OCTACLK_SOURCE);
    static const uint8_t ratios[] = {2, 3, 4, 5, 6, 8};
    const unsigned int count = sizeof(ratios) / sizeof(ratios[0]);
    unsigned int choice = count - 1U;

    for (unsigned int i = 0; i < count; i++) {
        if ((uint64_t) source > ((uint64_t) OSPI_B_PRV_MAX_OCTACLK_HZ * ratios[i])) {
            continue;
        }
        choice = i;
        if ((uint64_t) hz >= ((uint64_t) source / (2U * ratios[i]))) {
            break;
        }
    }
    return choice;
}

/* The bus clock the divider makes for a request */
static uint32_t ospi_prv_sck_for(uint32_t hz)
{
    static const uint8_t ratios[] = {2, 3, 4, 5, 6, 8};

    return R_BSP_SourceClockHzGet((fsp_priv_source_clock_t) BSP_CFG_OCTACLK_SOURCE) /
           (2U * ratios[ospi_prv_divider_for(hz)]);
}

static ospi_status_t ospi_prv_apply_frequency(int hz)
{
    static const bsp_clocks_octaclk_div_t dividers[] = {
        BSP_CLOCKS_OCTACLK_DIV_2, BSP_CLOCKS_OCTACLK_DIV_3, BSP_CLOCKS_OCTACLK_DIV_4,
        BSP_CLOCKS_OCTACLK_DIV_5, BSP_CLOCKS_OCTACLK_DIV_6, BSP_CLOCKS_OCTACLK_DIV_8,
    };
    unsigned int choice = ospi_prv_divider_for((uint32_t) hz);
    bsp_octaclk_settings_t octaclk =
    {
        .source_clock = (bsp_clocks_source_t) BSP_CFG_OCTACLK_SOURCE,
        .divider      = dividers[choice],
    };

    R_BSP_OctaclkUpdate(&octaclk);
    ospi_sck_hz = ospi_prv_sck_for((uint32_t) hz);
    return OSPI_STATUS_OK;
}

static void ospi_prv_reset_command_sets(void)
{
    ospi_dtr_usable = true;
    for (unsigned int i = 0; i < ospi_b_command_table.length; i++) {
        ospi_b_xspi_command_set_t *cs = &ospi_b_command_sets[i];
        bool dtr = ospi_prv_is_dtr(cs->protocol);

        cs->write_enable_command  = dtr ? 0x0606 : 0x06;
        cs->status_command        = dtr ? 0x0505 : 0x05;
        cs->status_needs_address  = dtr;
        cs->status_address       = 0;
        cs->status_address_bytes = dtr ? SPI_FLASH_ADDRESS_BYTES_4 : SPI_FLASH_ADDRESS_BYTES_1;
        cs->status_dummy_cycles   = dtr ? OSPI_B_PRV_OPI_REG_DUMMY : 0U;
        cs->program_command       = dtr ? 0x1212 : 0x02;
        cs->program_dummy_cycles  = 0;
        cs->read_command          = dtr ? 0xEEEE : 0x03;
        cs->read_dummy_cycles     = dtr ? 10U : 0U;
        cs->address_bytes         = SPI_FLASH_ADDRESS_BYTES_4;
        cs->address_msb_mask      = 0xF0;
    }
}

/* Configure the pins of the controller the pinmap names. On RA each
 * pin_function() call rewrites the whole PFS register, so there is no
 * pin_mode() to call separately. */
static void ospi_prv_configure_pins(const ospi_pinmap_t *pinmap)
{
    pin_function(pinmap->data0_pin, pinmap->data0_function);
    pin_function(pinmap->data1_pin, pinmap->data1_function);
    pin_function(pinmap->data2_pin, pinmap->data2_function);
    pin_function(pinmap->data3_pin, pinmap->data3_function);
    pin_function(pinmap->data4_pin, pinmap->data4_function);
    pin_function(pinmap->data5_pin, pinmap->data5_function);
    pin_function(pinmap->data6_pin, pinmap->data6_function);
    pin_function(pinmap->data7_pin, pinmap->data7_function);
    pin_function(pinmap->sclk_pin, pinmap->sclk_function);
    pin_function(pinmap->ssel_pin, pinmap->ssel_function);
    pin_function(pinmap->dqs_pin, pinmap->dqs_function);
#ifdef OSPI_FLASH_RESET
    /* RESET# of the device is the OM_RESET output of the controller. */
    pin_function(OSPI_FLASH_RESET,
                 RA_PIN_DATA_SPEED(RA_PIN_MODE_PERIPHERAL_PP, RA_PIN_PULL_NONE, IOPORT_PERIPHERAL_OSPI,
                                   RA_PIN_SPEED_HIGH));
#endif
}

/* Open the controller in 1S-1S-1S with the bus clock closest to hz from
 * below. The command sets go back to their defaults when asked for
 * (otherwise the write enable and status frames the upper layers noted
 * stay in use), and the device is reset when asked for, so that it is
 * found in its reset (SPI) state whatever the previous firmware or user
 * left it in. */
static ospi_status_t ospi_prv_open_controller(uint32_t hz, bool default_command_sets, bool reset_device)
{
    /* The OCTACLK is switched here: ospi_frequency() closes the controller
     * around a call of this function. */
    if (OSPI_STATUS_OK != ospi_prv_apply_frequency((int) hz)) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    ospi_b_extended_cfg.data_latch_delay_clocks = OSPI_B_DS_TIMING_DELAY_NONE;
    ospi_b_flash_cfg.spi_protocol = SPI_FLASH_PROTOCOL_1S_1S_1S;
    if (default_command_sets) {
        ospi_prv_reset_command_sets();
    }

    if (FSP_SUCCESS != R_OSPI_B_Open(&ospi_ctrl, &ospi_b_flash_cfg)) {
        return OSPI_STATUS_ERROR;
    }
    ospi_open = true;

    /* R_OSPI_B_Open applied the 1S-1S-1S command set: mirror what the
     * controller now holds. */
    ospi_selected_protocol = SPI_FLASH_PROTOCOL_1S_1S_1S;
    if (default_command_sets) {
        ospi_selected_read_command = ospi_b_command_sets[0].read_command;
        ospi_selected_read_dummy = ospi_b_command_sets[0].read_dummy_cycles;
        ospi_selected_address_bytes = (uint8_t) ospi_b_command_sets[0].address_bytes;
        ospi_selected_program_command = ospi_b_command_sets[0].program_command;
        ospi_selected_program_dummy = ospi_b_command_sets[0].program_dummy_cycles;
    }

    if (reset_device) {
        /* A warm MCU reset leaves the device in whatever mode the previous
         * firmware selected: reset it, so that the controller is opened
         * against a device in its reset (SPI) state. */
        ospi_prv_reset_device();
    }

    return OSPI_STATUS_OK;
}

/* Close the controller: the window stops answering. */
static void ospi_prv_close_controller(void)
{
    if (ospi_open) {
        /* Bus back to the reset protocol before closing. */
        (void) ospi_prv_select(SPI_FLASH_PROTOCOL_1S_1S_1S);

        R_OSPI_B_Close(&ospi_ctrl);
        ospi_open = false;
        ospi_prv_xip_mode = OSPI_XIP_UNMAPPED;
    }
}

/* The pinmap of the OSPI_B controller the pins belong to. */
static ospi_status_t ospi_prv_find_pinmap(ospi_pinmap_t *pinmap, PinName io0, PinName io1, PinName io2,
                                          PinName io3, PinName io4, PinName io5, PinName io6, PinName io7,
                                          PinName sclk, PinName ssel, PinName dqs)
{
    OSPIName ospi_data_first = (OSPIName) pinmap_peripheral(io0, PinMap_OSPI_DATA0);
    OSPIName ospi_data_second = (OSPIName) pinmap_peripheral(io4, PinMap_OSPI_DATA4);
    OSPIName ospi_data_third = (OSPIName) pinmap_peripheral(sclk, PinMap_OSPI_SCLK);
    OSPIName ospi_data_fourth = (OSPIName) pinmap_peripheral(ssel, PinMap_OSPI_SSEL);
    OSPIName ospi_data_fifth = (OSPIName) pinmap_peripheral(dqs, PinMap_OSPI_DQS);

    if (ospi_data_first != ospi_data_second || ospi_data_second != ospi_data_third ||
            ospi_data_third != ospi_data_fourth || ospi_data_fourth != ospi_data_fifth) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    pinmap->peripheral = (int) ospi_data_first;
    pinmap->data0_pin = io0;
    pinmap->data0_function = (int) pinmap_find_function(io0, PinMap_OSPI_DATA0);
    pinmap->data1_pin = io1;
    pinmap->data1_function = (int) pinmap_find_function(io1, PinMap_OSPI_DATA1);
    pinmap->data2_pin = io2;
    pinmap->data2_function = (int) pinmap_find_function(io2, PinMap_OSPI_DATA2);
    pinmap->data3_pin = io3;
    pinmap->data3_function = (int) pinmap_find_function(io3, PinMap_OSPI_DATA3);
    pinmap->data4_pin = io4;
    pinmap->data4_function = (int) pinmap_find_function(io4, PinMap_OSPI_DATA4);
    pinmap->data5_pin = io5;
    pinmap->data5_function = (int) pinmap_find_function(io5, PinMap_OSPI_DATA5);
    pinmap->data6_pin = io6;
    pinmap->data6_function = (int) pinmap_find_function(io6, PinMap_OSPI_DATA6);
    pinmap->data7_pin = io7;
    pinmap->data7_function = (int) pinmap_find_function(io7, PinMap_OSPI_DATA7);
    pinmap->sclk_pin = sclk;
    pinmap->sclk_function = (int) pinmap_find_function(sclk, PinMap_OSPI_SCLK);
    pinmap->ssel_pin = ssel;
    pinmap->ssel_function = (int) pinmap_find_function(ssel, PinMap_OSPI_SSEL);
    pinmap->dqs_pin = dqs;
    pinmap->dqs_function = (int) pinmap_find_function(dqs, PinMap_OSPI_DQS);
    return OSPI_STATUS_OK;
}

#if STATIC_PINMAP_READY
#define OSPI_INIT_DIRECT ospi_init_direct
ospi_status_t ospi_init_direct(ospi_t *obj, const ospi_pinmap_t *pinmap, uint32_t hz, uint8_t mode)
#else
#define OSPI_INIT_DIRECT _ospi_init_direct
static ospi_status_t _ospi_init_direct(ospi_t *obj, const ospi_pinmap_t *pinmap, uint32_t hz, uint8_t mode)
#endif
{
    if ((0U != mode) || (hz <= 0)) {
        /* The controller only supports SPI mode 0. */
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    ospi_prv_configure_pins(pinmap);
    obj->io0 = pinmap->data0_pin;
    obj->io1 = pinmap->data1_pin;
    obj->io2 = pinmap->data2_pin;
    obj->io3 = pinmap->data3_pin;
    obj->io4 = pinmap->data4_pin;
    obj->io5 = pinmap->data5_pin;
    obj->io6 = pinmap->data6_pin;
    obj->io7 = pinmap->data7_pin;
    obj->sclk = pinmap->sclk_pin;
    obj->ssel = pinmap->ssel_pin;
    obj->dqs = pinmap->dqs_pin;
    obj->hz = (int)hz;

    ospi_users++;
    if (ospi_open) {
        if (OSPI_XIP_UNMAPPED != ospi_prv_xip_mode) {
            /* The new user takes the bus over from the memory mapping of
             * the boot: the controller is closed and opened again below,
             * which leaves the device in its reset state like after a cold
             * boot. Code that reads the window must not run meanwhile. */
            ospi_prv_close_controller();
        } else {
            return OSPI_STATUS_OK;
        }
    }

    ospi_status_t status = ospi_prv_open_controller(hz, true, true);
    if (OSPI_STATUS_OK != status) {
        ospi_users--;
    }
    return status;
}

ospi_status_t ospi_free(ospi_t *obj)
{
    /* Only the last user tears the controller down. */
    if (ospi_users > 0) {
        ospi_users--;
    }

    if ((0 == ospi_users) && ospi_open) {
        if (ospi_prv_xip_requested) {
            /* The window goes back to the read-only mapping the board asked
             * for at boot; the pins stay configured. Code that reads the
             * window must not run meanwhile. */
            if (OSPI_STATUS_OK == ospi_prv_xip_map()) {
                return OSPI_STATUS_OK;
            }
        }

        ospi_prv_close_controller();

        /* Release the pins (function 0 = analog/reset state). */
        pin_function(obj->io0, 0);
        pin_function(obj->io1, 0);
        pin_function(obj->io2, 0);
        pin_function(obj->io3, 0);
        pin_function(obj->io4, 0);
        pin_function(obj->io5, 0);
        pin_function(obj->io6, 0);
        pin_function(obj->io7, 0);
        pin_function(obj->sclk, 0);
        pin_function(obj->ssel, 0);
        pin_function(obj->dqs, 0);
    }

    return OSPI_STATUS_OK;
}

ospi_status_t ospi_frequency(ospi_t *obj, int hz)
{
    if (hz <= 0) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    obj->hz = hz;
    if (!ospi_open) {
        return OSPI_STATUS_OK;
    }

    /* Changing the OCTACLK stops the controller: close it, change the
     * clock, open it, and restore the protocol that was selected. The
     * write and status frames of the command sets stay known; the DTR
     * calibration is repeated. */
    spi_flash_protocol_t protocol = ospi_selected_protocol;
    ospi_prv_close_controller();

    ospi_status_t status = ospi_prv_open_controller((uint32_t) hz, false, false);
    if (OSPI_STATUS_OK != status) {
        return status;
    }

    return ospi_prv_select(protocol);
}

/* ------------------------------------------------- memory mapped from boot */

#if defined(OSPI_FLASH_RESET)

/* Leave the window to the readers: the controller answers reads to the
 * memory area of the device and refuses writes (BMCTL0), until
 * R_OSPI_B_Open() enables both again for a user of the HAL. */
static void ospi_prv_window_read_only(void)
{
    R_XSPI0_Type *p_reg = ospi_ctrl.p_reg;

    ospi_prv_quiesce();
    p_reg->BMCTL0 = (p_reg->BMCTL0 & ~R_XSPI0_BMCTL0_CH0CS1ACC_Msk) |
                    (0x1UL << R_XSPI0_BMCTL0_CH0CS1ACC_Pos);
}

/* One SPI mode frame to the device: a 1 byte instruction, an address of
 * the given size when the command takes one, and up to 8 data bytes that
 * follow the address without latency. */
static ospi_status_t ospi_prv_spi_frame(uint32_t instruction, bool addressed, uint32_t address,
                                        ospi_address_size_t address_size, uint8_t *data, uint8_t data_length,
                                        uint8_t dummy_count, spi_flash_direct_transfer_dir_t direction)
{
    ospi_command_t command;
    uint64_t value = 0;

    memset(&command, 0, sizeof(command));
    command.instruction.value = instruction;
    command.address.disabled = !addressed;
    command.address.value = address;
    command.address.size = address_size;
    command.alt.disabled = true;
    command.dummy_count = dummy_count;

    if ((NULL != data) && (SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE == direction)) {
        value = ospi_prv_pack(data, data_length);
    }
    ospi_status_t status = ospi_prv_frame(SPI_FLASH_PROTOCOL_1S_1S_1S, &command,
                                          (0U != data_length) ? &value : NULL, data_length, direction);
    if ((OSPI_STATUS_OK == status) && (NULL != data) && (SPI_FLASH_DIRECT_TRANSFER_DIR_READ == direction)) {
        ospi_prv_unpack(value, data, data_length);
    }
    return status;
}

/* One DTR frame to the device in 8D-8D-8D: the 1 byte instruction, doubled
 * by the HAL, a 4 byte address, and up to 8 data bytes that follow the
 * address after the register latency of the profile. */
static ospi_status_t ospi_prv_opi_frame(uint32_t instruction, uint32_t address, uint8_t *data, uint8_t data_length,
                                        spi_flash_direct_transfer_dir_t direction)
{
    ospi_command_t command;
    uint64_t value = 0;

    memset(&command, 0, sizeof(command));
    command.instruction.value = instruction;
    command.instruction.bus_width = OSPI_CFG_BUS_OCTA_DTR;
    command.instruction.size = OSPI_CFG_INST_SIZE_16;
    command.address.disabled = false;
    command.address.value = address;
    command.address.size = OSPI_CFG_ADDR_SIZE_32;
    command.address.bus_width = OSPI_CFG_BUS_OCTA_DTR;
    command.alt.disabled = true;
    command.data.bus_width = OSPI_CFG_BUS_OCTA_DTR;

    if ((NULL != data) && (SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE == direction)) {
        value = ospi_prv_pack(data, data_length);
    }
    ospi_status_t status = ospi_prv_frame(SPI_FLASH_PROTOCOL_8D_8D_8D, &command,
                                          (0U != data_length) ? &value : NULL, data_length, direction);
    if ((OSPI_STATUS_OK == status) && (NULL != data) && (SPI_FLASH_DIRECT_TRANSFER_DIR_READ == direction)) {
        ospi_prv_unpack(value, data, data_length);
    }
    return status;
}

/* Status register 1 of the SEMPER device in SPI mode, waited for until the
 * device is no longer busy. */
static ospi_status_t ospi_prv_semper_status(uint8_t *status)
{
    uint8_t value = OSPI_B_PRV_SEMPER_SR1_WIP;
    uint32_t loops = OSPI_B_PRV_READY_LOOPS;

    while (value & OSPI_B_PRV_SEMPER_SR1_WIP) {
        if (0U == loops) {
            return OSPI_STATUS_ERROR;
        }
        loops--;
        if (OSPI_STATUS_OK != ospi_prv_spi_frame(OSPI_B_PRV_SEMPER_INST_RDSR1, false, 0U, OSPI_CFG_ADDR_SIZE_24,
                                                 &value, 1U, 0U, SPI_FLASH_DIRECT_TRANSFER_DIR_READ)) {
            return OSPI_STATUS_ERROR;
        }
    }
    *status = value;
    return OSPI_STATUS_OK;
}

/* Write enable and one register write on a SEMPER device in SPI mode. The
 * device is waited for afterwards, unless the write takes it out of SPI
 * mode: it no longer answers SPI frames from then on. */
static ospi_status_t ospi_prv_semper_write(uint32_t address, ospi_address_size_t address_size, uint8_t value,
                                           bool stays_in_spi)
{
    uint8_t status = 0;
    ospi_status_t result = ospi_prv_semper_status(&status);

    if (OSPI_STATUS_OK == result) {
        result = ospi_prv_spi_frame(OSPI_B_PRV_SEMPER_INST_WREN, false, 0U, OSPI_CFG_ADDR_SIZE_24,
                                    NULL, 0U, 0U, SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE);
    }
    if (OSPI_STATUS_OK == result) {
        result = ospi_prv_spi_frame(OSPI_B_PRV_SEMPER_INST_RDSR1, false, 0U, OSPI_CFG_ADDR_SIZE_24,
                                    &status, 1U, 0U, SPI_FLASH_DIRECT_TRANSFER_DIR_READ);
    }
    if ((OSPI_STATUS_OK == result) && (0U == (status & OSPI_B_PRV_SEMPER_SR1_WEL))) {
        result = OSPI_STATUS_ERROR;
    }
    if (OSPI_STATUS_OK == result) {
        result = ospi_prv_spi_frame(OSPI_B_PRV_SEMPER_INST_WRAR, true, address, address_size,
                                    &value, 1U, 0U, SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE);
    }
    if (OSPI_STATUS_OK == result) {
        /* The register takes some time to be written, which the device
         * does not report as busy. */
        R_BSP_SoftwareDelay(100, BSP_DELAY_UNITS_MICROSECONDS);
        if (stays_in_spi) {
            result = ospi_prv_semper_status(&status);
        }
    }
    return result;
}

/* Whether a volatile register of the device reads a value in SPI mode (the
 * device has 4 byte addresses once CFR2V is written): its data starts
 * latency clocks after the address. */
static bool ospi_prv_semper_reads(uint32_t address, uint8_t latency, uint8_t value)
{
    uint8_t read = 0;

    for (uint32_t loops = 0U; loops < 100U; loops++) {
        if (OSPI_STATUS_OK != ospi_prv_spi_frame(OSPI_B_PRV_SEMPER_INST_RDAR, true, address,
                                                 OSPI_CFG_ADDR_SIZE_32, &read, 1U, latency,
                                                 SPI_FLASH_DIRECT_TRANSFER_DIR_READ)) {
            break;
        }
        if (read == value) {
            return true;
        }
        R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MICROSECONDS);
    }
    return false;
}

/* The JEDEC ID of the device in SPI mode */
static uint32_t ospi_prv_semper_id(void)
{
    uint8_t id[4] = {0, 0, 0, 0};

    (void) ospi_prv_spi_frame(OSPI_B_PRV_SEMPER_INST_RDID, false, 0U, OSPI_CFG_ADDR_SIZE_24,
                              id, 4U, 0U, SPI_FLASH_DIRECT_TRANSFER_DIR_READ);
    return (uint32_t) ospi_prv_pack(id, 4U);
}

static bool ospi_prv_semper_known(uint32_t id)
{
    return (OSPI_B_PRV_SEMPER_ID_S28HL == id) || (OSPI_B_PRV_SEMPER_ID_S28HS == id);
}

/* Identify the device and set it up for memory mapped reads in SPI mode;
 * *dtr tells whether the data strobe of the controller can be calibrated.
 * The device is in its reset state: SPI mode, 3 byte addresses. */
static ospi_status_t ospi_prv_xip_setup_spi(bool *dtr)
{
    const uint8_t *pattern = (const uint8_t *) ospi_prv_calibration_pattern;
    uint8_t chunk[64];
    bool present = true;
    bool blank = true;
    uint32_t jedec_id = 0;
    ospi_status_t status;

    /* The device answers at once after a reset out of a mode it worked in,
     * and takes a few milliseconds after a reset out of a mode it did not
     * answer in. The ID is read until it is that of a SEMPER device: nothing
     * is sent to, or written into, any other device. */
    for (uint32_t loops = 0U; (loops < 10000U) && !ospi_prv_semper_known(jedec_id); loops++) {
        jedec_id = ospi_prv_semper_id();
    }
    if (!ospi_prv_semper_known(jedec_id)) {
        return OSPI_STATUS_ERROR;
    }

    /* 4 byte addresses for the memory mapped reads, and the read latencies
     * of the DTR mode. The device takes 3 byte addresses for the first of
     * these writes and 4 byte addresses from the second on; with CFR3V
     * written, the data of a register read starts one clock after the
     * address, and not right away as before. */
    status = ospi_prv_semper_write(OSPI_B_PRV_SEMPER_CFR2V, OSPI_CFG_ADDR_SIZE_24, OSPI_B_PRV_SEMPER_CFR2V_VALUE,
                                   true);
    if (OSPI_STATUS_OK == status) {
        status = ospi_prv_semper_write(OSPI_B_PRV_SEMPER_CFR3V, OSPI_CFG_ADDR_SIZE_32, OSPI_B_PRV_SEMPER_CFR3V_VALUE,
                                       true);
    }
    if (OSPI_STATUS_OK == status) {
        if (!ospi_prv_semper_reads(OSPI_B_PRV_SEMPER_CFR2V, OSPI_B_PRV_SEMPER_RDAR_LATENCY,
                                   OSPI_B_PRV_SEMPER_CFR2V_VALUE) ||
                !ospi_prv_semper_reads(OSPI_B_PRV_SEMPER_CFR3V, OSPI_B_PRV_SEMPER_RDAR_LATENCY,
                                       OSPI_B_PRV_SEMPER_CFR3V_VALUE)) {
            status = OSPI_STATUS_ERROR;
        }
    }
    if (OSPI_STATUS_OK != status) {
        return status;
    }

    /* The calibration pattern of the controller: there already, or to be
     * programmed into the blank erase unit, or out of reach when the erase
     * unit holds data. */
    for (uint32_t offset = 0U; offset < OSPI_B_CALIBRATION_UNIT; offset += sizeof(chunk)) {
        ospi_prv_window_read(OSPI_B_CALIBRATION_OFFSET + offset, chunk, sizeof(chunk));
        for (uint32_t i = 0U; i < sizeof(chunk); i++) {
            uint32_t at = offset + i;
            present = present && ((at >= OSPI_B_CALIBRATION_BYTES) || (chunk[i] == pattern[at]));
            blank = blank && (0xFFU == chunk[i]);
        }
    }
    if (present) {
        *dtr = true;
        return OSPI_STATUS_OK;
    }
    if (!blank) {
        *dtr = false;
        return OSPI_STATUS_OK;
    }

    /* The pattern is one ECC word of the device, programmed into the blank
     * erase unit. */
    status = ospi_prv_window_program(false, pattern, OSPI_B_CALIBRATION_OFFSET, OSPI_B_CALIBRATION_BYTES);
    *dtr = (OSPI_STATUS_OK == status);
    return OSPI_STATUS_OK;
}

/* What the window returns in SPI mode and, once the DTR mode is selected,
 * has to return again: OSPI_B_PRV_XIP_SAMPLE_BYTES at the head of the
 * array and at the calibration pattern. */
static uint8_t ospi_prv_xip_sample[2][2U * OSPI_B_PRV_XIP_SAMPLE_BYTES];

static void ospi_prv_xip_sample_read(uint8_t *sample)
{
    ospi_prv_window_read(0U, sample, OSPI_B_PRV_XIP_SAMPLE_BYTES);
    ospi_prv_window_read(OSPI_B_CALIBRATION_OFFSET, sample + OSPI_B_PRV_XIP_SAMPLE_BYTES,
                         OSPI_B_PRV_XIP_SAMPLE_BYTES);
}

/* Whether the device is in the DTR protocol: it answers the status read of
 * the command set, CFR5V reads the OPI mode back, and the window returns
 * what it returned in SPI mode. */
static ospi_status_t ospi_prv_xip_verify_dtr(void)
{
    uint8_t cfr5v[2] = {0, 0};
    ospi_status_t status;

    if (!ospi_prv_device_answers()) {
        return OSPI_STATUS_ERROR;
    }
    status = ospi_prv_opi_frame(OSPI_B_PRV_SEMPER_INST_RDAR, OSPI_B_PRV_SEMPER_CFR5V, cfr5v, 2U,
                                SPI_FLASH_DIRECT_TRANSFER_DIR_READ);
    if (OSPI_STATUS_OK != status) {
        return status;
    }
    if (OSPI_B_PRV_SEMPER_CFR5V_OPI != cfr5v[0]) {
        return OSPI_STATUS_ERROR;
    }
    ospi_prv_xip_sample_read(ospi_prv_xip_sample[1]);
    return (0 == memcmp(ospi_prv_xip_sample[0], ospi_prv_xip_sample[1], sizeof(ospi_prv_xip_sample[0]))) ?
           OSPI_STATUS_OK : OSPI_STATUS_ERROR;
}

/* Map the flash in SPI mode, from the reset state of the device on. */
static ospi_status_t ospi_prv_xip_map_spi(bool *dtr)
{
    /* From the reset state of the device on: what is open is closed first
     * (the mapping owns the controller, whatever a user of the HAL or a
     * failed attempt of the DTR mode left open). */
    ospi_prv_close_controller();

    ospi_status_t status = ospi_prv_open_controller(OSPI_B_PRV_XIP_SPI_HZ, true, true);

    if (OSPI_STATUS_OK == status) {
        status = ospi_prv_xip_setup_spi(dtr);
    }
    if (OSPI_STATUS_OK != status) {
        ospi_prv_close_controller();
        return status;
    }
    ospi_prv_xip_mode = OSPI_XIP_SPI;
    return OSPI_STATUS_OK;
}

/* Whether 8 bytes of the calibration pattern read correctly in a manual
 * frame of the DTR protocol, the data strobe sampled with the delay
 * WRAPCFG.DSSFTCS1 holds. */
static bool ospi_prv_ds_reads(const uint8_t *pattern, uint32_t offset)
{
    ospi_b_xspi_command_set_t *cs = ospi_prv_command_set(SPI_FLASH_PROTOCOL_8D_8D_8D);
    uint64_t value = 0;

    return (OSPI_STATUS_OK == ospi_prv_direct(SPI_FLASH_PROTOCOL_8D_8D_8D, cs->read_command, 2U,
                                              OSPI_B_CALIBRATION_OFFSET + offset, OSPI_B_PRV_OPI_ADDR_BYTES,
                                              &value, 8U, cs->read_dummy_cycles,
                                              SPI_FLASH_DIRECT_TRANSFER_DIR_READ)) &&
           (value == ospi_prv_pack(pattern + offset, 8U));
}

/* The data strobe sampling window of the controller at the clock applied:
 * the delays of WRAPCFG.DSSFTCS1 (cells, 0 to OSPI_B_PRV_DS_CELLS) for
 * which the calibration pattern reads correctly. The window narrows as
 * the clock rises, and with it the margin the sampling delay has against
 * the variations of the board: on the EK-RA8M1 it is all 32 cells wide up
 * to OCTACLK 120 MHz, 11 cells at 160 MHz and 2 cells at 200 MHz. The
 * delay found by the calibration is put back afterwards. */
static uint32_t ospi_prv_ds_window(const uint8_t *pattern, uint8_t *first, uint8_t *last)
{
    R_XSPI0_Type *p_reg = ospi_ctrl.p_reg;
    uint32_t calibrated = (p_reg->WRAPCFG & R_XSPI0_WRAPCFG_DSSFTCS1_Msk) >> R_XSPI0_WRAPCFG_DSSFTCS1_Pos;
    uint32_t width = 0U;

    *first = 0U;
    *last = 0U;
    ospi_prv_quiesce();
    for (uint32_t delay = 0U; delay <= OSPI_B_PRV_DS_CELLS; delay++) {
        p_reg->WRAPCFG = (p_reg->WRAPCFG & ~R_XSPI0_WRAPCFG_DSSFTCS1_Msk) |
                         (delay << R_XSPI0_WRAPCFG_DSSFTCS1_Pos);
        if (ospi_prv_ds_reads(pattern, 0U) && ospi_prv_ds_reads(pattern, 8U)) {
            if (0U == width) {
                *first = (uint8_t) delay;
            }
            *last = (uint8_t) delay;
            width++;
        }
    }
    p_reg->WRAPCFG = (p_reg->WRAPCFG & ~R_XSPI0_WRAPCFG_DSSFTCS1_Msk) |
                     (calibrated << R_XSPI0_WRAPCFG_DSSFTCS1_Pos);
    ospi_prv_quiesce();
    return width;
}

/* Take the flash, mapped in SPI mode with its registers set for the DTR
 * mode, to 8D-8D-8D at the fastest clock at which the controller samples
 * the data strobe with a margin. When that fails the flash is mapped in
 * SPI mode instead. */
static ospi_status_t ospi_prv_xip_map_dtr(void)
{
    static const uint32_t ceilings[] = OSPI_B_PRV_XIP_SCK_CEILINGS;
    const unsigned int count = sizeof(ceilings) / sizeof(ceilings[0]);
    const uint8_t *pattern = (const uint8_t *) ospi_prv_calibration_pattern;
    bool accepted = false;
    ospi_status_t status;
    bool spi;
    uint32_t tried = 0U;
    uint32_t calibrated = 0U;
    uint32_t width = 0U;
    uint8_t first = 0U;
    uint8_t last = 0U;

    ospi_prv_xip_sample_read(ospi_prv_xip_sample[0]);

    /* OPI mode is entered with a register write in SPI mode: the device
     * speaks OPI from the next frame on. */
    status = ospi_prv_semper_write(OSPI_B_PRV_SEMPER_CFR5V, OSPI_CFG_ADDR_SIZE_32,
                                   OSPI_B_PRV_SEMPER_CFR5V_OPI, false);

    for (unsigned int i = 0U; (OSPI_STATUS_OK == status) && !accepted && (i < count); i++) {
        uint32_t hz = ospi_prv_sck_for(ceilings[i]);

        width = 0U;
        if (hz == tried) {
            /* The divider makes no clock between this ceiling and the one before. */
            continue;
        }
        tried = hz;

        /* The OCTACLK may only be changed while the OSPI module is stopped
         * (R_BSP_OctaclkUpdate() stops it): the controller is closed and
         * opened again, which does not reach the device, idle in its new
         * mode. */
        ospi_prv_close_controller();
        status = ospi_prv_open_controller((int) hz, true, false);
        if (OSPI_STATUS_OK != status) {
            break;
        }
        /* Selecting the DTR protocol runs the data strobe calibration of
         * the controller against the pattern in the flash, which puts the
         * sampling delay into the middle of the window it finds. */
        if (OSPI_STATUS_OK == ospi_prv_select(SPI_FLASH_PROTOCOL_8D_8D_8D)) {
            width = ospi_prv_ds_window(pattern, &first, &last);
        }
        calibrated = (R_XSPI0->WRAPCFG & R_XSPI0_WRAPCFG_DSSFTCS1_Msk) >> R_XSPI0_WRAPCFG_DSSFTCS1_Pos;

        if ((width > (2U * OSPI_B_PRV_DS_MARGIN)) && ((uint32_t) first + OSPI_B_PRV_DS_MARGIN <= calibrated) &&
                (calibrated + OSPI_B_PRV_DS_MARGIN <= (uint32_t) last)) {
            accepted = true;
        }
    }
    if (!accepted && (0U != width) && ((uint32_t) first <= calibrated) && (calibrated <= (uint32_t) last)) {
        /* No clock with a margin on this board: the slowest one, as long
         * as the device is sampled right at all. */
        accepted = true;
    }
    if (!accepted) {
        status = OSPI_STATUS_ERROR;
    }
    if (OSPI_STATUS_OK == status) {
        status = ospi_prv_xip_verify_dtr();
    }
    if (OSPI_STATUS_OK == status) {
        ospi_prv_xip_mode = OSPI_XIP_OCTA_DTR;
        return OSPI_STATUS_OK;
    }

    /* No DTR mode: the device is reset on the way (which also returns it
     * to SPI mode and its register defaults) and mapped in SPI mode. */
    return ospi_prv_xip_map_spi(&spi);
}

/* Map the flash as read-only data (ospi_xip.h): the controller is closed,
 * the device reset and set up in SPI mode, then taken to the DTR mode
 * when the calibration pattern is available. */
static ospi_status_t ospi_prv_xip_map(void)
{
    ospi_status_t status;
    bool dtr = false;

    ospi_prv_configure_pins(&ospi_prv_xip_pinmap);

    status = ospi_prv_xip_map_spi(&dtr);
    /* The DTR mode is tried twice: the first frames after the device
     * changed its mode may come too early for it. */
    for (unsigned int attempt = 0U; (OSPI_STATUS_OK == status) && dtr && (attempt < 2U); attempt++) {
        status = ospi_prv_xip_map_dtr();
        if (OSPI_XIP_OCTA_DTR == ospi_prv_xip_mode) {
            break;
        }
    }
    if (OSPI_STATUS_OK != status) {
        ospi_prv_close_controller();
        return status;
    }

    /* Nothing goes through the window but reads, until a user of the HAL
     * opens the controller again. What the CPU cached of the window may be
     * older than the flash if a user programmed it. */
    ospi_prv_window_read_only();
    SCB_CleanInvalidateDCache();
    SCB_InvalidateICache();
    return OSPI_STATUS_OK;
}

#endif /* OSPI_FLASH_RESET */

ospi_xip_mode_t ospi_xip_mode(void)
{
    return ospi_prv_xip_mode;
}

#if !defined(OSPI_FLASH_RESET)
/* Without a RESET# line the device could not be taken back to SPI mode for a user of the HAL. */
ospi_status_t ospi_xip_boot_map(PinName io0, PinName io1, PinName io2, PinName io3,
                                PinName io4, PinName io5, PinName io6, PinName io7,
                                PinName sclk, PinName ssel, PinName dqs)
{
    (void) io0;
    (void) io1;
    (void) io2;
    (void) io3;
    (void) io4;
    (void) io5;
    (void) io6;
    (void) io7;
    (void) sclk;
    (void) ssel;
    (void) dqs;
    return OSPI_STATUS_ERROR;
}
#else
ospi_status_t ospi_xip_boot_map(PinName io0, PinName io1, PinName io2, PinName io3,
                                PinName io4, PinName io5, PinName io6, PinName io7,
                                PinName sclk, PinName ssel, PinName dqs)
{
    ospi_status_t status = ospi_prv_find_pinmap(&ospi_prv_xip_pinmap, io0, io1, io2, io3, io4, io5, io6, io7,
                                                sclk, ssel, dqs);

    if (OSPI_STATUS_OK == status) {
        status = ospi_prv_xip_map();
    }

    /* A flash the mapping fails for is not mapped again when a user of the HAL releases the bus. */
    ospi_prv_xip_requested = (OSPI_STATUS_OK == status);
    return status;
}
#endif

/* ------------------------------------------------------------------ write */

ospi_status_t ospi_write(ospi_t *obj, const ospi_command_t *command, const void *data, size_t *length)
{
    (void)obj;

    if ((NULL == data) || (NULL == length) || (0 == *length)) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    spi_flash_protocol_t protocol;
    ospi_status_t status = ospi_prv_map_protocol(command, &protocol);
    if (OSPI_STATUS_OK != status) {
        return status;
    }
    bool dtr = ospi_prv_is_dtr(protocol);
    if (dtr && !ospi_dtr_usable) {
        return OSPI_STATUS_ERROR;
    }

    /* Page program through the XIP window: R_OSPI_B_Write issues WREN
     * plus the program command of the command set. */
    if (!command->address.disabled) {
        ospi_b_xspi_command_set_t *cs = ospi_prv_command_set(protocol);
        uint8_t address_bytes = dtr ? OSPI_B_PRV_OPI_ADDR_BYTES : ospi_prv_address_bytes(command->address.size);

        cs->program_command      = ospi_prv_opcode(protocol, command->instruction.value);
        cs->program_dummy_cycles = ospi_prv_dummy_cycles(protocol, command->dummy_count);
        cs->address_bytes        = (spi_flash_address_bytes_t) (address_bytes - 1U);
        cs->address_msb_mask     = (OSPI_B_PRV_OPI_ADDR_BYTES == address_bytes) ? 0xF0U : 0x00U;

        status = ospi_prv_select(protocol);
        if (OSPI_STATUS_OK != status) {
            return status;
        }
        if ((cs->program_command != ospi_selected_program_command) ||
                (cs->program_dummy_cycles != ospi_selected_program_dummy) ||
                ((uint8_t) cs->address_bytes != ospi_selected_address_bytes)) {
            ospi_prv_quiesce();
            if (FSP_SUCCESS != R_OSPI_B_SpiProtocolSet(&ospi_ctrl, protocol)) {
                return OSPI_STATUS_ERROR;
            }
            ospi_selected_program_command = cs->program_command;
            ospi_selected_program_dummy = cs->program_dummy_cycles;
            ospi_selected_address_bytes = (uint8_t) cs->address_bytes;
        }

        if (dtr && !ospi_prv_device_answers()) {
            return OSPI_STATUS_ERROR;
        }
        return ospi_prv_window_program(dtr, (const uint8_t *) data, command->address.value, *length);
    }

    /* Everything else (register writes): manual commands, at most 8 data
     * bytes per transaction. */
    size_t done = 0;
    while (done < *length) {
        uint8_t chunk = (uint8_t) (((*length - done) > OSPI_B_PRV_DIRECT_MAX) ?
                                   OSPI_B_PRV_DIRECT_MAX : (*length - done));
        uint64_t value = ospi_prv_pack((const uint8_t *) data + done, chunk);
        status = ospi_prv_frame(protocol, command, &value, chunk, SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE);
        if (OSPI_STATUS_OK != status) {
            return status;
        }
        done += chunk;
    }
    return OSPI_STATUS_OK;
}

/* ------------------------------------------------------------------- read */

ospi_status_t ospi_read(ospi_t *obj, const ospi_command_t *command, void *data, size_t *length)
{
    (void)obj;

    if ((NULL == data) || (NULL == length) || (0 == *length)) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    spi_flash_protocol_t protocol;
    ospi_status_t status = ospi_prv_map_protocol(command, &protocol);
    if (OSPI_STATUS_OK != status) {
        return status;
    }

    /* Fast path: memory mapped window read. Rewrite the auto-issued read
     * command, latency and address length so the window transaction
     * matches the requested frame, then memcpy from the window. */
    if (!command->address.disabled) {
        bool dtr = ospi_prv_is_dtr(protocol);
        uint32_t address = command->address.value;
        if (dtr && !ospi_dtr_usable) {
            return OSPI_STATUS_ERROR;
        }

        ospi_b_xspi_command_set_t *cs = ospi_prv_command_set(protocol);
        uint8_t address_bytes = dtr ? OSPI_B_PRV_OPI_ADDR_BYTES : ospi_prv_address_bytes(command->address.size);

        cs->read_command      = ospi_prv_opcode(protocol, command->instruction.value);
        cs->read_dummy_cycles = ospi_prv_dummy_cycles(protocol, command->dummy_count);
        cs->address_bytes     = (spi_flash_address_bytes_t) (address_bytes - 1U);
        cs->address_msb_mask  = (OSPI_B_PRV_OPI_ADDR_BYTES == address_bytes) ? 0xF0U : 0x00U;

        status = ospi_prv_select(protocol);
        if (OSPI_STATUS_OK != status) {
            return status;
        }
        if (dtr && !ospi_dtr_usable) {
            return OSPI_STATUS_ERROR;
        }
        if ((cs->read_command != ospi_selected_read_command) || (cs->read_dummy_cycles != ospi_selected_read_dummy) ||
                ((uint8_t) cs->address_bytes != ospi_selected_address_bytes)) {
            ospi_prv_quiesce();
            if (FSP_SUCCESS != R_OSPI_B_SpiProtocolSet(&ospi_ctrl, protocol)) {
                return OSPI_STATUS_ERROR;
            }
            ospi_selected_read_command = cs->read_command;
            ospi_selected_read_dummy = cs->read_dummy_cycles;
            ospi_selected_address_bytes = (uint8_t) cs->address_bytes;
        }

        if (dtr && !ospi_prv_device_answers()) {
            return OSPI_STATUS_ERROR;
        }
        ospi_prv_window_read(address, data, *length);
        return OSPI_STATUS_OK;
    }

    /* Manual path, for reads without an address (ID, status and
     * configuration registers): at most 8 data bytes per transaction. */
    size_t done = 0;
    while (done < *length) {
        uint8_t chunk = (uint8_t) (((*length - done) > OSPI_B_PRV_DIRECT_MAX) ?
                                   OSPI_B_PRV_DIRECT_MAX : (*length - done));
        uint64_t value = 0;
        status = ospi_prv_frame(protocol, command, &value, chunk, SPI_FLASH_DIRECT_TRANSFER_DIR_READ);
        if (OSPI_STATUS_OK != status) {
            return status;
        }
        ospi_prv_unpack(value, (uint8_t *) data + done, chunk);
        done += chunk;
    }
    return OSPI_STATUS_OK;
}

/* -------------------------------------------------------- command transfer */

ospi_status_t ospi_command_transfer(ospi_t *obj, const ospi_command_t *command,
                                    const void *tx_data, size_t tx_size,
                                    void *rx_data, size_t rx_size)
{
    (void)obj;

    if ((tx_size > OSPI_B_PRV_DIRECT_MAX) || (rx_size > OSPI_B_PRV_DIRECT_MAX)) {
        return OSPI_STATUS_INVALID_PARAMETER;
    }

    spi_flash_protocol_t protocol;
    ospi_status_t status = ospi_prv_map_protocol(command, &protocol);
    if (OSPI_STATUS_OK != status) {
        return status;
    }
    if (ospi_prv_is_dtr(protocol) && !ospi_dtr_usable) {
        return OSPI_STATUS_ERROR;
    }

    /* Transmit first, then receive with the same command (two bus cycles),
     * matching the other implementations. Command-only frames (WREN, WRDI,
     * erase, reset sequences...) carry no data and must still be clocked
     * out. */
    if ((NULL != tx_data) && (tx_size > 0)) {
        uint64_t value = ospi_prv_pack((const uint8_t *) tx_data, tx_size);
        status = ospi_prv_frame(protocol, command, &value, (uint8_t) tx_size, SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE);
    } else if ((NULL != rx_data) && (rx_size > 0)) {
        uint64_t value = 0;
        status = ospi_prv_frame(protocol, command, &value, (uint8_t) rx_size, SPI_FLASH_DIRECT_TRANSFER_DIR_READ);
        if (OSPI_STATUS_OK == status) {
            ospi_prv_unpack(value, (uint8_t *) rx_data, rx_size);
        }
    } else {
        status = ospi_prv_frame(protocol, command, NULL, 0, SPI_FLASH_DIRECT_TRANSFER_DIR_WRITE);
        if ((OSPI_STATUS_OK == status) && ospi_prv_is_erase(protocol, command)) {
            ospi_prv_window_erased();
        }
    }

    if (OSPI_STATUS_OK == status) {
        ospi_prv_note_write_enable(protocol, command);
        ospi_prv_note_status_read(protocol, command);
    }
    return status;
}

/* ------------------------------------------------------ pinmap-based init */

ospi_status_t ospi_init(ospi_t *obj, PinName io0, PinName io1, PinName io2, PinName io3,
                        PinName io4, PinName io5, PinName io6, PinName io7,
                        PinName sclk, PinName ssel, PinName dqs, uint32_t hz, uint8_t mode)
{
    ospi_pinmap_t static_pinmap;
    ospi_status_t status = ospi_prv_find_pinmap(&static_pinmap, io0, io1, io2, io3, io4, io5, io6, io7,
                                                sclk, ssel, dqs);

    if (OSPI_STATUS_OK != status) {
        return status;
    }

    return OSPI_INIT_DIRECT(obj, &static_pinmap, hz, mode);
}

const PinMap *ospi_master_sclk_pinmap(void)
{
    return PinMap_OSPI_SCLK;
}

const PinMap *ospi_master_ssel_pinmap(void)
{
    return PinMap_OSPI_SSEL;
}

const PinMap *ospi_master_dqs_pinmap(void)
{
    return PinMap_OSPI_DQS;
}

const PinMap *ospi_master_data0_pinmap(void)
{
    return PinMap_OSPI_DATA0;
}

const PinMap *ospi_master_data1_pinmap(void)
{
    return PinMap_OSPI_DATA1;
}

const PinMap *ospi_master_data2_pinmap(void)
{
    return PinMap_OSPI_DATA2;
}

const PinMap *ospi_master_data3_pinmap(void)
{
    return PinMap_OSPI_DATA3;
}

const PinMap *ospi_master_data4_pinmap(void)
{
    return PinMap_OSPI_DATA4;
}

const PinMap *ospi_master_data5_pinmap(void)
{
    return PinMap_OSPI_DATA5;
}

const PinMap *ospi_master_data6_pinmap(void)
{
    return PinMap_OSPI_DATA6;
}

const PinMap *ospi_master_data7_pinmap(void)
{
    return PinMap_OSPI_DATA7;
}

#endif
