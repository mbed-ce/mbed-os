# Mbed CE Changelog

All notable changes to this project will be documented in this file.

The format is based on [CHANGELOG.md][CHANGELOG.md]
and this project adheres to [Semantic Versioning][Semantic Versioning].

<!-- 
UNRELEASED CHANGES - add all changes committed to Mbed here pending the next release

## [major.minor.patch] - yyyy-mm-dd

A message that notes the main changes in the update.

### Added
- Memory map script (memap) responsible for showing size breakdown after a build has been completely rewritten:
  - Now uses modern Python code style with type annotations and passes a linter and type checker
  - Results can be formatted as a Pydantic model and dumped to JSON (with a new format that includes a lot more information)
  - Most dependence on hardcoded output section names has been removed; instead, output sections are classified based on their location in the target's memory banks and whether the linker assigns them a VMA. This allows memap to properly support output sections beyond the traditional set, such as noncached, shared, and thread-local memory.
- All Kinetis K-series and KWx1-series targets gained support for DMA SPI transfers. This used to only be implemented for K64F-based targets.
- Kinetis K-series targets gained support for open-drain I/O pins
- Flash API is now supported on Teensy4.0/4.1
- LPC546xx:
  - An error will now be generated if you try to use the same Flexcomm instance for two different peripherals (e.g. use FC0 as both UART and SPI)
  - `spi_get_capabilities()` is now supported
  - SPI pins are now tri-stated when an SPI is destroyed

### Changed
- All MCUX SDK drivers for all NXP devices have been updated to the latest version
- MCUX SDK drivers are now stored in an [external submodule](https://github.com/mbed-ce/mbed-mcux-sdk) which is only cloned when needed. This should reduce the size of the Mbed OS source tree by a fair amount.
- Several targets renamed for parity with other Kinetis boards and overall consistency:
  - `KL43Z` -&gt; `FRDM_KL43Z`
  - `K64F` -&gt; `FRDM_K64F`
  - `K66F` -&gt; `FRDM_K66F`
  - `K22F` -&gt; `FRDM_K22F`
  - `K82F` -&gt; `FRDM_K82F`
  - `KW41Z` -&gt; `FRDM_KW41Z`
  - `LPC546XX` -&gt; `LPCXPRESSO_54628`
- Mbed now requires a Python version from 3.10 through 3.14 to compile. Python 3.8 and 3.9 are no longer supported.
- STM32 I2C preparation for restoring I2C after DeepStop2.
  
### Deprecated

### Fixed
- Mbed TLS now locks the shared PSA key store and random generator when running under the RTOS, so separate threads can use TLS 1.3 connections at the same time.
- Cache invalidation bug that could cause crashes/assert failures when using Ethernet on STM32H7 has been fixed. 
- ResetReason API now works correctly on STM32H7 devices with the Arduino bootloader (e.g. Arduino Giga and Arduino Portenta H7)
- Fixed assert failure due to double free in Nanostack Ethernet packet layer
- Fixed pinmap error that occured when you powered down and then re-powered-up the CYW43xxx Wi-Fi driver (WhdSTAInterface)
- Fixed spurious "Error setting semaphore" message when powering down CYW43xxx Wi-Fi driver
- All Kinetis board definitions now use the modern `ARDUINO_UNO` form factor instead of the deprecated `ARDUINO` form factor
- All Kinetis MCUs:
  - Fixed incorrect flag checking leading to race condition that caused I2C single-byte API to sometimes transfer incorrect data or hang the bus
  - Fixed I2C slave being completely nonfunctional
- KL43: Fix speed of us ticker (3MHz) not matching value of `US_TICKER_PERIOD_DEN` constant. This caused inconsistencies such as `wait_us()` not waiting the correct amount of time.
- MIMXRT105x/6x: Add mitigation for issue with LP ticker that caused intermittent freezing
- LPC546xx:
  - Sending 16-bit words with the transactional SPI API now works correctly
  - Fixed incomplete pinmaps, all Flexcomm pins now mapped
  - Flexcomm clock source changed to 48MHz instead of 12MHz, enabling higher UART baudrates to be hit (theoretically up to 9.6MHz)
  - Fixed I2C not detecting address NACKs and always reporting transactions as successful
  - Fixed I2C slave implementation being completely nonfunctional since day 1 of this device existing in Mbed
  - Fixed SPI slave not working properly if MISO is unmapped and you don't manually send dummy bytes
- I2C driver: 
  - Fixed asynchronous I2C error handling so events always reach the driver for cleanup; application callbacks still follow the requested event mask.
  - Improved deep sleep lock and unlock handling.
  - Several smaller state and error handling issues.
- STM32 I2C implementaion:
  - Repeated START framing, including transfers that keep the bus held.
  - Improved IP V1 NACK detection and cleanup.
  - IP V2 single-byte addressing and transfer size handling.
  - Handled START followed by STOP without an address on IP V2, and added timeout reporting during restart preparation.
  - Prevented slave reads from writing beyond the application buffer.


### Removed
- `LPC54114` target removed (due to low/no current usage and the high effort that would be required to update it)

### Security
- Fix issue allowing a malicious DNS server to perform an out-of-bounds write via a crafted DNS response
  - The write address is semi-controllable, allowing 10 bytes of arbitrary data to be written at a positive offset of up to ~16 bits from a heap-allocated buffer
  - This issue was reported by @Pratikshresth as [GHSA-m9wp-f9r5-9cm9](https://github.com/mbed-ce/mbed-os/security/advisories/GHSA-m9wp-f9r5-9cm9)
- Fix issue allowing a malicious Bluetooth device to cause out-of-bounds read of memory in Mbed.
  - It is not believed that this could cause a crash or memory corruption, but fixing it anyway as a precaution.
  - This issue was reported by @Alireza-87 as [GHSA-2qj9-m59q-m5m5](https://github.com/mbed-ce/mbed-os/security/advisories/GHSA-2qj9-m59q-m5m5)

_______________________________________________________________________________
 
 -->

<!--
EXAMPLE

## [7.x.y] - 2021-06-02

Lorem Ipsum dolor sit amet.

### Added

- Cat pictures hidden in the library
- Added beeswax to the gears

### Changed

- Updated localisation files

-->

_______________________________________________________________________________

## [7.1.0] - 2026-09-29

### Added

- Enabled UART FIFOs on supported STM32 peripherals so they can buffer multiple incoming bytes while waiting for interrupts to be handled.
- Added `i2c_get_capabilities()` function, which can be used to determine what detailed I2C features the hardware supports. This is primarily intended to be used by the Mbed test suite but can also be used in user applications that want to be cross-platform
- Added support for Real-Time Transfer (RTT), a method of transferring text from a target device using a debugger connection. RTT allows getting UART console-like behavior at a higher speed and with no additional wires to the target.
  - RTT can be used automatically by Mbed via the `target.console-rtt` JSON option, or manually in code by linking the `mbed-rtt` CMake library and using the `RTTHandle` class.
  - RTT is supported in the JLINK, OPENOCD, and PYOCD upload methods. RTT can be used with command-line development and VS Code, but not with CLion at this time.
- Added a new `MBED_NONCACHED` define which can be used to store global variables in non-cached memory on devices with a data cache. This is supported on STM32F7, STM32H7, and MIMXRT (which I believe are the only currently supported MCUs with a D-cache)
- Added a new global, `mbed_used_mpu_regions`, which gives the number of MPU regions used by Mbed. This is intended to allow applications to also use the MPU without creating breakages in the future if Mbed uses additional MPU regions.
- Added new header, `mbed_math_helpers.h`, containing some useful math functions. Currently this contains `mbed_integer_log_2()` and `mbed_is_power_of_two()`
- MPU configuration code gained the ability to create a noncached section and a ram function section (for code that has to be executed out of RAM). This RAM function section is an exception to the normal limitations on RAM execution.
- Added Rx FIFO overflow flag to `BufferedSerial`. This allows detecting if the Rx buffer has overflowed (likely as a hint that its size should be increased)
- Added `BufferedSerial::tx_buffer_size()` and `BufferedSerial::rx_buffer_size()` to check the current size of the Tx and Rx buffers.
- Added a hook allowing `USBDevice` subclasses to send additional string descriptors, via the new `USBDevice::string_ext_desc()` virtual.
- Added missing `UnbufferedSerial::set_baud()` function which was previously not exposed.
- Added missing functions for enabling serial flow control with a static pinmap
- EFM32 Giant Gecko Series 0:
  - `EFM32GG_STK3700` added upload method config
- MIMXRT117x: Memory bank configuration is now supported in the linker script.
- RP2xxx
  - `RASPBERRY_PI_PICO_W` board target added (though note that the wi-fi module on this board is not currently supported, and would take a huge amount of effort to support, so the utility of this board with Mbed compared to the non-W version is limited).
  - `SFE_THING_PLUS_RP2040` board target added for the [SparkFun Thing Plus RP2040 board](https://www.sparkfun.com/sparkfun-thing-plus-rp2040.html)
  - MPU configuration support added
  - Support for single-byte i2c operations implemented (allowing features like the I2C EEPROM block device to work).
  - DEVICE_SLEEP support added, so RP2 chips can now go to sleep or deep sleep when not running any threads.
  - Per-device unique MAC addresses are now implemented, using the unique identifier built into the QSPI flash chip
  - SPI driver now supports 16-bit word size
- RP235x
  - RP235x target family added, containing two boards to start, `RASPBERRY_PI_PICO_2` and `OLIMEX_RP2350_PICO2_XL`
  - LP ticker support added using new POWMAN always-on timer peripheral
- Added the new `STM32WB0` MCU family with the `STM32WB09xE` MCU and `NUCLEO_WB09KE` development-board targets.

### Changed
- Reworked targets CMake code to only recurse into the subdir for the current target family, which should speed up the CMake configure a bit
- The `I2C` class now keeps track of the I2C bus state and prevents you from doing operations that are obviously wrong, such as calling `start()` before `stop()` or calling `write_byte()` before `start()`. Previously these operations would get passed down to the HAL API which may or may not have appropriate error handling for them.
- The `I2C` class now detects and rejects attempts to perform a zero-length transaction on hardware which does not support it.
- Use `-Werror=return-type` in the default GCC flags so that a missing return statement in a function becomes a fatal error
- On targets with a data cache (`__DCACHE_PRESENT` is defined), one additional MPU region is used to implement the new non-cacheable memory support.
- STM32F4
  - HAL driver update to `stm32f4xx-hal-driver` v1.8.5 (2025), now integrated as a submodule.
  - CMSIS device update to `cmsis-device-f4` v2.6.11 (2025), now integrated as a submodule.
  - Standardized ROM names in `cmsis_mcu_descriptions` across STM32F4 targets.
  - STM32F4 `system_clock.c` were consolidate into five clock configuration files that are choosed by labels in targets.json5
  - Updated STM32F4 config/init files by consolidating Mbed changes with latest upstream templates and Ethernet HAL sections were removed from config (Mbed does not use ST Ethernet stack here)
  - Added target metadata cleanup (`adc-vref`, `hse-value` for all F4 targets).
  - Replaced per-target linker scripts with one common STM32F4 linker script. CCM RAM was added into STM32F4 linker script (related to F429/F439)
  - F4 Vector table size and vector start is now covered by linker script and all cmsis_nvic.h files were removed
  - Startup files are automatically selected from CMSIS submodule according to labels in targets.json5
- STM32F7
  - HAL driver update to `stm32f7xx-hal-driver` v1.3.3 (2025), now integrated as a submodule.
  - CMSIS device update to `cmsis-device-f7` v1.2.10 (2025), now integrated as a submodule.
  - Standardized ROM names in `cmsis_mcu_descriptions` across STM32F7 targets.
  - Replaced per-target linker scripts with one common STM32F7 linker script.
  - Replaced most STM32F7 `system_clock.c` files with one common clock configuration.
  - Added target metadata cleanup (`adc-vref`, `hse-value` for all F7 targets).
  - Updated STM32F7 config/init files by consolidating Mbed changes with latest upstream templates. Removed unused Ethernet HAL sections from config (Mbed does not use ST Ethernet stack here)
  - Applied interim local HAL fixes until upstream release includes them: https://github.com/STMicroelectronics/stm32f7xx-hal-driver/issues/23
  - F7 Vector table size and vector start is now covered by linker script and all cmsis_nvic.h files were removed
  - Startup files are automatically selected from CMSIS submodule according to labels in targets.json5
  - `mem-size` of lwIP stack increased from default 4000 to 16384
- RP2xxx
  - SDK updated from 1.5.1 to 2.2.0
  - Pin naming scheme changed. Now the MCU I/O pins are named as `IO_xx` instead of `pxx`. Additionally, `PICO_Pxx` constants are added which match the numbering of the header pins on the PCB.
  - FIFO turned on for the UART, which should significantly improve the ability of code to handle rapidly arriving serial bytes
  - The `POWER_ON` reset reason is no longer supported on RP2040 because it could also be [erroneously triggered for non-actual-power-on reasons](https://forums.raspberrypi.com/viewtopic.php?p=2378084), like flashing code through OpenOCD. Mbed now returns the unknown reset reason if this flag is set in HW.
- STM32H5/H7
  - `mem-size` of lwIP stack increased to 32768 from default 4000
- ESP32 Wi-Fi driver
  - Added tested working modules and their firmware version
  - Added note to increase RX buffer size to ensure data integrity and system stability
  - Updated code to get RSSI from ESP32 module
  - Exposed `restart()` function of underpining `ESP32` instance to gracefully handle unstable Wi-Fi connections 
  - STM32: Refactored and consolidated LSE/LSI oscillator init code. Added new `target.lsc-boot-startup` option to determine whether low speed clock is started at boot (new behavior) or only when first used (old behavior, on most targets)
  
### Deprecated

### Fixed
- STM32: Improved compatibility across HAL variants by removing obsolete clock-control shims and guarding optional RCC/PWR macros.
- Fixed `realloc(ptr, 0)` leaking the original allocation when heap statistics are enabled
- Added fixes aimed at improving Greentea stability for KV/FlashIAP (STM32F7) and USBSerial paths.
- Fixed inability to create a serial flow control static pinmap with only CTS or RTS defined, instead of both.
- MIMXRT105x:
  - MIMXRT1050_EVK: Fixed build error due to typos
  - Fixed SPI SCLK frequency being several times higher than set due to clock config error (#564)
- Fixed memory leak with Nanostack memory manager that caused the stack to run of memory when used with zero-copy Ethernet drivers
- EFM32:
  - Fixed build failure on all `EFM32GG990F1024` targets caused falsely added TRNG peripheral
  - Set `deep-sleep-latency` to 1ms to account for the wake-up delay on `EFM32GG_STK3700` boards
- LPC17xx:
  - Fixed I2C single-byte API continuing to send bytes after being NACKed
  - Fix inability to use software RTS/CTS flow control on UART due to incorrect pinmap logic in HAL driver
- STM32L4:
  - Fixed multiple bugs causing hardware-accelerated multi-block AES encryption and decryption to produce incorrect results
- RP2xxx:
  - Fixed issue where reading from an I2C master in slave mode could put the I2C peripheral in a bad state if the master transferred
    more bytes than expected
  - Fixed issue where reading from an I2C master in slave mode could hang forever if the master ends the transaction early
  - Fixed issue where writing to an I2C master in slave mode would always return success regardless of success/failure
  - Fixed assert failure when calling SPI::write() with a zero-length Tx or Rx buffer
  - Fixed PWMs stopping themselves when the period is changed.
  - Implemented missing USB endpoint abort function, so `USBDevice::endpoint_abort()` is no longer a no-op
  - Implemented memory manager for USB DPRAM and proper deallocation of endpoint buffers, so USB will no longer die once a certain number of endpoints are created and destroyed over the life of the application.
- RP2040:
  - Fixed RTC not counting until the time was first set (just calling `RealTimeClock::init()` was not enough)
- Fixed issue where if the same setting was overridden in multiple different `target_override` blocks in mbed_app.json, only one of the overrides would be processed
- Fixed `Timer` class not being included in Doxygen docs due to misplaced #ifdef
- Rewrote and improved docs for `Timer` and `LowPowerTimer` classes
- Functions tagged as `MBED_DEPRECATED` will now show as deprecated in the Doxygen docs

### Removed
- Target Uhuru Raven (STM32F7) has been removed due to market availability (it is still possible to use it with release Mbed-os 7.0.0)
- Target ARCH MAX (STM32F407) has been removed due to market availability - discontinued (still possible to use it with release Mbed-os 7.0.0)
- STM32F4 MCUs without dev board were removed 26/34 (still possible to use it with release Mbed-os 7.0.0). Will be covered by Custom target.

### Security
- Patch for [GHSA-5qpv-7prj-rgv7](https://github.com/mbed-ce/mbed-os/security/advisories/GHSA-5qpv-7prj-rgv7), a bug allowing a malicious connected Bluetooth device to force memory corruption of Mbed OS by sending a specific packet.
  - This can easily be exploited to make the Mbed device crash, and there might potentially be ways to use it to intentionally modify memory as well (though this has not been confirmed).

_______________________________________________________________________________

## [7.0.0] - 2026-2-14

### Added
- New upload method system allows flashing boards as part of a CMake build, using one of a number of available debug tools
   - This system currently has config files for around half of all Mbed OS targets, and we are adding more as we test them.
- New memory bank system, so the build system can know about what memory banks exist on a target and make this available to the OS and linker script
- Mbed CE is now available as a PlatformIO framework, via a new adapter layer (inspired by the ESP-IDF implementation) that reads build system data from CMake and converts the equivalent structures in SCons.
- Memory mapper (script that runs after a program is built and prints info to the console) now shows a fill percentage for each memory bank on your chip. This should help you understand which banks you still have space in to use!
- All STM32 devices now support DMA for SPI
- New `RP2040` MCU family added, containing `RASPBERRY_PI_PICO` target
- New MIMXRT family targets added: Teensy 4.0, Teensy 4.1, MIMXRT1060_EVK
- New `STM32U0` MCU family added, containing `NUCLEO_U083RC` target
- New `STM32H5` MCU family added, containing `NUCLEO_H503RB` and `NUCLEO_H563ZI` targets
- Generic Ethernet MAC driver framework (`CompositeEMAC`) and generic Ethernet PHY driver (`GenericEthPHY`) added
  (though only some targets currently use the new system)
- `ARDUINO_GIGA_CM7` and `ARDUINO_GIGA_CM4` targets added to `STM32H7` MCU family
- `ARDUINO_NICLA_SENSE_ME` target added to `NRF52832` MCU family
- `ARDUINO_NANO33BLE` target and Portenta targets (which previously existed in Mbed but weren't really usable) updated with the correct linker script configuration and upload methods, so they can be used to develop for these boards without any additional Arduino software.
- Support for the LPC1769 CPU and the `LPCXPRESSO_LPC1769` target that uses it
- All JSON files can now be written as JSON5 instead, allowing comments and hex values to be used (yesssss)
- Add an `nsapi_strerror()` function to convert an nsapi_error_t to a string
- `Apollo3` MCU family: Add support for analog inputs and PWM outputs
- `LPC546XX` MCU family: Add support in linker script for crash capture RAM and use of SRAMX bank as additional heap
- `STM32H7`: 
    - Added `target.enable-overdrive-mode` option to control whether the CPU core runs at the highest clock speed or not. The default depends on the specific target. Previously this was always enabled, violating the datasheet specifications on targets where the power scheme for the CPU prevents using overdrive mode.
    - External oscillator frequency range expanded to support any frequency between 4MHz and 50MHz that is divisible by 2MHz or 5MHz
- `STM32U0`:
    - External oscillator frequency range expanded to support any frequency between 4MHz and 50MHz that is divisible by 4MHz or 5MHz
- Add support for using an ESP32 chip as an external wifi-fi interface via [ESP AT firmware](https://github.com/espressif/esp-at). This functionality can be accessed by adding the `ESPRESSIF_ESP32` component to your application.
- `SDBlockDevice` can now use async SPI, allowing other threads to execute while large SD card transfers are ongoing
- `CacheAlignedBuffer` class added, providing a way to manage DMA buffers on cores that have a CPU cache
- LwIP stack assertions can now be turned on through a new `lwip.asserts-enabled` JSON option, which can help you find issues and invalid configurations more easily.

### Changed

- CMake is now the only way to build Mbed. CMake build system has been substantially rewritten and extended.
- All JSON config options are required to be in `skewer-case`. If an option is found that is not in skewer-case, it is converted (for compatibility) and a warning is printed
- All JSON files are now validated against a Pydantic schema when being loaded to ensure they contain valid data. Currently, invalid mbed_app.json's are still allowed even if they don't pass the schema for compatibility.
- `I2C` class updated to use enums for return codes, and to rename the single byte read/write functions to clearer names.
- Update CMSIS to version 6 and include it as a submodule, rather than by copying in the source to the mbed-os repo.
- `PORTENTA_H7_CM[7/4]` targets renamed to `ARDUINO_PORTENTA_H7_CM[7/4]` for consistency
- On many Arduino target boards with wi-fi support, a large (300kB+) firmware blob needs to be available to load into the wi-fi chip. Previously, this was always read from an external QSPI flash, with no way built-in to Mbed to actually load this image. Now, unless the `target.wifi-driver-in-qspi-flash` option is set to true, the binary will be included with the main application so that things work out of the box (at the cost of some program flash). 
- `Apollo3` MCU family: PinMode open-drain values now use standard names (`OpenDrain`, `OpenDrainPullUp`, etc) and are properly documented
- NXP `MIMXRT105x` MCU family: 
    - Fix always using the slow (528MHz) clock speed. This is now controlled by a new `target.enable-overdrive-mode` which can be changed to 0 to run at the slower clock speed (needs to be done for certain chip part numbers)
    - Sleep and external RAM disabled (for now) to improve reliability
- Add destructor to `SPISlave` which calls `spi_free()`. This makes sure that resources used by the SPI slave can actually be cleaned up when it is destroyed.
- Implement missing reference counting code in `SPI` destructor that would actually free the SPI bus and its associated resources. This fixes problems across multiple targets where the SPI peripheral and/or its DMA channels were not released, so destroying and re-creating an SPI class would fail.
- If you called `SPI::select()` to manually select an SPI device, then did an async transfer, previously the device would always be deselected at the end of the async transfer. Now it is not, allowing an asynchronous operation to be used as only _part_ of a larger transfer, which opens up some new ways to use SPI.
- Enabled SHA-1 format CA certificates by default. This consumes a bit more space but prevents cryptic errors in the default configuration. See also https://github.com/ARMmbed/mbed-os/issues/8638

### Fixed

- All STM32 MCU families:
  - QSPI and OSPI drivers updated to use DMA internally. While they still don't support asynchronous transfers, the transfer rate has been substantially improved.
  - SDIO HAL layer for STM32 chips to interact with Infineon wi-fi modules has been significantly rewritten. While some weirdness remains, it is substantially less janky.
  - Ethernet drivers for all STM32 devices completely rewritten from scratch to avoid the troubled HAL drivers, perform better, properly support multicast, and be compatible with the CPU cache.
  - PWM driver updated to use [smarter](https://github.com/mbed-ce/mbed-os/pull/283) prescaler selection logic. This provides much, much higher duty cycle resolution when frequencies of 100+ kHz are used.
  - CAN FD support implemented for MCUs with HW support for it
  - Fix bug where calling I2CSlave::frequency() after constructing the object would wipe out the I2C address in the registers, causing the I2C slave to not respond to any messages on the bus
  - Fix I2C slave read operation erroneously returning an error (0 bytes) if the master transferred less bytes than expected by the slave, instead of returning the actual number of bytes transferred.
- `STM32U5`: Fix very slow wake-up from deep sleep due to incorrect MSIRANGE constant used
- `STM32H7`:
  - Fix some MCUs having an out-of-spec HSI frequency when using internal HSI oscillator, causing e.g. UART to not work. Cause was clock code incorrectly setting the HSI calibration value.
  - Fix AnalogIn failing to init when using the HSI oscillator
  - Fix inability to use the LPUART peripherals above 9600 baud due to buggy clock code
- `STM32L4`: Fix unusual linker script on many STM32L4 MCUs that only allocated 1k of stack space to the application in baremetal mode, regardless of total RAM or heap usage. This caused the application to crash HARD (can't even run the fault handler) if it used more than 1k of stack.
- `Apollo3` MCU family:
  - Fixed an issue where if a pin was configured as an open-drain output, reading it would always return the written state of the pin instead of its actual electrical state.
  - Fix infinite hang in UART interrupt handler caused by noise / invalid data on UART Rx line 
  - Fix UART Rx FIFO threshold being set incorrectly, meaning if you send only a few bytes, it may never show up on the Mbed side
  - Fix setting interrupts for both rise and fall on the same pin causing no interrupts to be delivered
  - Fix bug where calling InterruptIn::read() after constructing the InterruptIn but before calling rise() or fall() would always return 0 instead of the actual logic level on the pin
- `LPC546xx` MCU family: Fix default MPU configuration that erroneously write-protected the SRAMX memory bank
- `LPC17xx` MCU family:
  - Support for open drain pin modes
  - Fix the blue LED not blinking on fatal error in Mbed 6 due to missing LED #define's
  - Split-heap support, so that the 2nd memory bank can be used as additional heap if not used for Ethernet
  - 16-bit SPI transfers fixed
  - Fix destroying and recreating an I2C object causing the next transfer to fail
  - Rewrite I2C slave HAL to behave as documented (e.g. I2CSlave::read() would return one more byte than actually read)
  - Fix destroying a PwmOut not stopping the PWM signal
  - Fix reading the pulse width and period from a PwmOut just returning raw register values rather than correctly scaled numbers
  - Ethernet driver completely rewritten. It now supports multicast and uses memory more efficiently, and is more resilient against several HW bugs on LPC17xx
- Nuvoton `M480` MCU family:
  - Rewrite Ethernet driver to use new driver framework
  - Fix I2C slave NACKing the last byte from the master when receiving
  - Fix asynchronous I2C doing a repeated start instead of a stop at the end of the transaction
  - Fix SPI not handling a word size != 1 byte
  - Fix aborting interrupt-based async SPI transfers (though aborting DMA transfers [remains broken](https://github.com/mbed-ce/mbed-os/issues/466) and will likely require help from Nuvoton to fix)
  - Fix issues where DMA channels would be leaked when a DMA-using SPI instance was reinitialized
  - Work around errata where, if a watchdog reset was encountered while in power-down mode, the chip would not reboot cleanly
- NXP/Freescale `K64F` MCU family:
  - Fix SPI always sending 0 as the fill data for the upper word in 16-bit mode, regardless of `set_default_write_value()` setting.
  - Fix inability to do async SPI transfers with word sizes greater than 8 bits
  - Fix infinite hang if you used a single-byte SPI transfer after an async one
  - Fix all DMA SPI transactions being done twice due to incorrect ISR logic
- NXP `MIMXRT105x` MCU family:
  - Fix setting the serial format putting the UART peripheral in an invalid configuration due to trying to store an 32-bit register value in a 8-bit integer
  - Fix using a higher core voltage than needed when running at 528MHz, wasting energy
  - Fix CPU clock always changing to 600MHz when exiting deep sleep, even if configured for 528MHz
- `K64F` and `MIMXRT105x` MCU families: Fix SPI frequency being reset back to default if you called `SPI::format()` after `SPI::frequency()`
- Infineon WHD wi-fi driver now uses the Mbed memory manager instead of directly depending on LwIP. This means it can now be used with Nanostack ([kind of](https://github.com/mbed-ce/mbed-os/issues/505)) and the EMAC unit tests
- tdbstore library: fix off-by-one error causing false error when `kv_set` is called with data exactly equal to the available storage capacity
- Fix QSPIF quirks logic to handle `MX25L12833F` SPI flash (as used on Arduino Portenta)
- Fix heap size as reported by `mbed_stats_heap_get()` not including the size of the second heap on split-heap targets
- Fix undefined behavior when `PwmOut::resume()` is called on a PwmOut that was created from a static pinmap
- Fixed aborting an SPI transfer still leaving the chip selected if GPIO CS is used
- Fixed init order issue causing `QSPIFBlockDevice` and `OSPIFBlockDevice` to potentially behave incorrectly if declared as global objects.

### Removed
- Removed support for ARM Compiler, as we could not get a version to use for testing, and having to maintain linker scripts in two different formats was not a good use of time.
- Removed support for all GigaDevices MCUs as we could not find a way to buy the dev boards for testing here in the
    US, and there was some evidence that the target boards that Mbed supported were no longer being manufactured at all
- Similarly, removed support for all Samsung MCUs as we could not find a way to buy the dev boards for testing.
- Removed a number of target boards which appear to have been EOLed (or never actually released!):
  - `SFE_EDGE`
  - `SFE_EDGE2`
  - `CYBSYSKIT_01`
  - `MTS_DRAGONFLY_F413RH`
  - `WIO_3G`
  - `WIO_BG96`
  - `RHOMBIO_L476DMW1K`
  - `ADV_WISE_1570`
  - `MTS_DRAGONFLY_L496VG`
- The Mbed CLI 1 python-based build system has been removed
- The `PlatformMutex` class has been removed. This class was useless because `rtos::Mutex` is available as a stub in baremetal builds, so there is no need for another layer of abstraction over it.
- Removed useless `SPISlave::frequency()` function. This function does not actually work because the SPI master sets the clock frequency; the slave has no control over it.
- SPINANDBlockDevice was moved out of the Mbed CE source tree and into a library: https://github.com/mbed-ce-libraries-examples/MacronixFlash
- Quectel cellular modems were moved out of the Mbed CE source tree and into their own library: https://github.com/mbed-ce-libraries-examples/Quectel-Cellular-Driver
  - Note that as of this writing, not all the drivers have been updated for compatibility with the Mbed CE build system yet.

### Security
- Fix several CVEs that could cause memory corruption / code execution by a malicious Bluetooth chip connected to the HCI interface. See the PRs ([1](https://github.com/mbed-ce/mbed-os/pull/384), [2](https://github.com/mbed-ce/mbed-os/pull/385), [3](https://github.com/mbed-ce/mbed-os/pull/386), [4](https://github.com/mbed-ce/mbed-os/pull/387), [5](https://github.com/mbed-ce/mbed-os/pull/388), [6](https://github.com/mbed-ce/mbed-os/pull/374)) for details.

_______________________________________________________________________________

[CHANGELOG.md]: https://keepachangelog.com/en/1.1.0/
[Semantic Versioning]: http://semver.org/

<!-- markdownlint-configure-file {
    "MD022": false,
    "MD024": false,
    "MD030": false,
    "MD032": false
} -->
<!--
    MD022: Blanks around headings
    MD024: No duplicate headings
    MD030: Spaces after list markers
    MD032: Blanks around lists
-->
