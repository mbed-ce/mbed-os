/* Copyright (c) 2025 Jamie Smith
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

#include "GenericEthPhy.h"
#include "ThisThread.h"

namespace mbed {

using namespace std::chrono_literals;

namespace LAN87XX {

/// Driver for the Microchip LAN8742 & LAN8720 PHY
/// Datasheet: https://ww1.microchip.com/downloads/aemDocuments/documents/OTH/ProductDocuments/DataSheets/DS_LAN8742_00001989A.pdf
///            https://ww1.microchip.com/downloads/en/devicedoc/8720a.pdf
/// @{

inline constexpr GenericEthPhy::Config DefaultConfig = {
    .OUI = 0x1F0,
    .model_min = 0x0F, // LAN8720
    .model_max = 0x13, // LAN8742
    .address = 0, // Address set via PHYAD[0] strap.
};

class Driver : public GenericEthPhy {
public:
    explicit Driver(GenericEthPhy::Config const &config = DefaultConfig):
        GenericEthPhy(config)
    {}
};


/// @}

}

namespace IP101G {

/// Driver for the IC+ IP101Gx PHY
/// Datasheet: https://www.lcsc.com/datasheet/lcsc_datasheet_IC-Plus-IP101GR_C79324.pdf
/// @{

inline constexpr GenericEthPhy::Config DefaultConfig = {
    .OUI = 0x90C3,
    .model_min = 0x5,
    .model_max = 0x5,
    .address = 1, // Address set via strapping pins, 1 is used on Nuvoton boards
};

class Driver : public GenericEthPhy {
public:
    explicit Driver(GenericEthPhy::Config const &config = DefaultConfig):
        GenericEthPhy(config)
    {}
};


/// @}

}

namespace DP8384X {

/// Driver for the  DP8384X PHY
/// Datasheet: https://www.ti.com/lit/ds/symlink/dp83848c.pdf
///            https://www.ti.com/lit/ds/symlink/dp83849i.pdf
/// @{

inline constexpr GenericEthPhy::Config DefaultConfig = {
    .OUI = 0x80017,
    .model_min = 0x09, // DP83848VV, DP83849I
    .model_max = 0x0A, // DP83848C/I/VYB/YB
    .address = 1, // Address set via PHYAD[0] strap.
    .resetLowTime = std::chrono::microseconds(100),
    .resetHighTime = std::chrono::milliseconds(167) // Cold reset time, per DP83848 datasheet section 4.7.1
};

class Driver : public GenericEthPhy {
public:
    explicit Driver(GenericEthPhy::Config const &config = DefaultConfig):
        GenericEthPhy(config)
    {}

    CompositeEMAC::ErrCode setLoopbackEnabled(bool enabled) override {
        auto err = GenericEthPhy::setLoopbackEnabled(enabled);
        if(err != CompositeEMAC::ErrCode::SUCCESS) {
            return err;
        }

        // DP83848 has an unacknowledged errata where the loopback mode takes a very long time to initialize.
        // While the datasheet says it should be 550us, it's actually closer to 75ms.
        // To figure out when it has actually enabled, check the descrambler lock bit.
        // https://e2e.ti.com/support/interface-group/interface/f/interface-forum/738500/dp83848-ep-internal-loopback-not-working-sometimes

        if(enabled) {
            uint16_t phyStsVal = 0;
            while(!(phyStsVal & (1 << 9))) { // DESCRAMBLER_LOCK bit
                rtos::ThisThread::sleep_for(1ms);
                mac->mdioRead(config.address, 0x10, phyStsVal); // PHYSTS register
            }
        }

        return CompositeEMAC::ErrCode::SUCCESS;
    }
};


/// @}

}

namespace DP83825 {

    /// Driver for the  DP83825 PHY
    /// Datasheet: https://www.ti.com/lit/ds/symlink/dp83825i.pdf?ts=1796389145257&ref_url=https%253A%252F%252Fwww.ti.com%252Fproduct%252Fde-de%252FDP83825I
    /// @{

    inline constexpr GenericEthPhy::Config DefaultConfig = {
        .OUI = 0x80028,
        .model_min = 0x14,
        .model_max = 0x14,
        .address = 0, // Address set via CRS_DV and RX_D0 straps (see Table 6-9)
        .resetLowTime = std::chrono::microseconds(25),
        .resetHighTime = std::chrono::milliseconds(50) // Power-up time per table 5.6
    };

    class Driver : public GenericEthPhy {
    public:
        explicit Driver(GenericEthPhy::Config const &config = DefaultConfig):
            GenericEthPhy(config)
        {}
    };


    /// @}

}

namespace KSZ8081 {

    /// Driver for the KSZ8081 PHY
    /// Datasheet: https://ww1.microchip.com/downloads/en/devicedoc/00002199a.pdf (-RNA variant)
    ///            https://ww1.microchip.com/downloads/en/devicedoc/ksz8081mnx-rnb.pdf (-RNB variant)
    /// @{

    inline constexpr GenericEthPhy::Config DefaultConfig = {
        // Datasheet information about the OUI is confusing, the stated OUI (0x10A1) is incorrect
        // and the bit mapping is also incorrect, but the register values are right and give an OUI of 0x885
        .OUI = 0x885,
        .model_min = 0x16,
        .model_max = 0x16,
        .address = 0, // Address set via PHYAD[1:0] strap on CRS_DV pin (default pulldown)

        // Reset times per the text under Table 7-5
        .resetLowTime = std::chrono::microseconds(500),
        .resetHighTime = std::chrono::microseconds(100)
    };

    class Driver : public GenericEthPhy {
    public:
        explicit Driver(GenericEthPhy::Config const &config = DefaultConfig):
            GenericEthPhy(config)
        {}

        CompositeEMAC::ErrCode init() override {
            auto ret = GenericEthPhy::init();
            if(ret != CompositeEMAC::ErrCode::SUCCESS) {
                return ret;
            }

            if(MBED_CONF_EPHY_KSZ8081_REFCLK_SEL) {
                // Configure ref clk selection based on config
                uint16_t phycr2Val;
                mac->mdioRead(config.address, 0x1F, phycr2Val);
                phycr2Val |= 1 << 7;
                mac->mdioWrite(config.address, 0x1F, phycr2Val);
            }

            return CompositeEMAC::ErrCode::SUCCESS;
        }
    };


    /// @}

}

/**
 * @brief Obtains the PHY driver for Ethernet port 0.
 *
 * The default implementation constructs a built-in driver (given by \c nsapi.emac-phy-model ) using the
 * configured MDIO address ( \c nsapi.emac-phy-mdio-address ).  However, it can be overridden by the
 * application if it wishes to use another phy driver class!
 *
 * @return Phy driver class instance, or nullptr if none is configured.
 */
MBED_WEAK CompositeEMAC::PHYDriver *get_eth_phy_driver()
{
#ifdef MBED_CONF_EPHY_MODEL
    static GenericEthPhy::Config driverConfig = MBED_CONF_EPHY_MODEL::DefaultConfig;
#ifdef MBED_CONF_EPHY_MDIO_ADDRESS
    driverConfig.address = MBED_CONF_EPHY_MDIO_ADDRESS;
#endif
    static MBED_CONF_EPHY_MODEL::Driver driver(driverConfig);
    return &driver;
#else
    return nullptr;
#endif
};

}
