# Mbed OS upload method configuration file for target EK_RA8M1
# To change any of these parameters from their default values, set them in your build script between where you
# include app.cmake and where you add mbed os as a subdirectory.

# General config parameters
# -------------------------------------------------------------
# The on-board debugger is a SEGGER J-Link OB (RA4M2), so J-Link (SWD) is
# the default upload method for this board.
set(UPLOAD_METHOD_DEFAULT JLINK)

# Config options for MBED
# -------------------------------------------------------------

set(MBED_UPLOAD_ENABLED FALSE)

# Config options for PYOCD
# -------------------------------------------------------------
set(PYOCD_UPLOAD_ENABLED TRUE)
set(PYOCD_TARGET_NAME R7FA8M1AH)
set(PYOCD_CLOCK_SPEED 4000k)

# Config options for JLINK
# -------------------------------------------------------------

set(JLINK_UPLOAD_ENABLED TRUE)
set(JLINK_CPU_NAME R7FA8M1AH_OSPI)
set(JLINK_CLOCK_SPEED 4000)
set(JLINK_UPLOAD_INTERFACE SWD)

# Config options for E2LITE
# ------------------------------------------------------------

set(E2LITE_UPLOAD_ENABLED TRUE)
set(E2LITE_RFP_DEVICE RA) # RFP only knows the generic "RA" device name (auto-detect), not exact part numbers
