#pragma once
#include <stdint.h>
#include <string>

#include "Sys.h"

// The cell in the enclosure, as read through the divider on GPIO 35.
//
// The board layer returns a voltage (lib/boardstuff, read_battery_mv); this
// turns it into the two things the panel shows -- a smoothed voltage and a
// percentage -- and publishes both as resources of the panel itself, `battery`
// and `battery_voltage`, so the rest of the network can see a panel running
// down without anyone walking over to it.
//
// The percentage is a lookup on resting voltage for a single lithium cell. It is
// an estimate and behaves like one: it sags while the backlight is at full and
// recovers when the panel rests, and it reads high while the cell is charging.
//
// Whether it is charging comes from the MCP73871 charger board, whose two
// status outputs are on GPIO 22 (STAT1, "C") and GPIO 21 (STAT2, "D"):
//
//   STAT1   STAT2   meaning
//   low     high    charging (preconditioning, constant current or voltage)
//   high    low     charge complete
//   low     low     fault (cell temperature or the safety timer)
//   high    high    not charging: no input power, or no cell
//
// That is published as a third resource, `battery_charge`, one of
// "charging", "charged", "fault" or "discharging".
//
// One case the two pins cannot tell apart: on battery alone, the chip also
// pulls STAT1 low as a low-battery warning (below about 3.1V). Telling that from
// charging needs the PG pin, which is not wired, so a nearly flat cell on no
// power reads as "charging" for the last few minutes before it cuts out.

enum class ChargeState : uint8_t
{
    Discharging, // no input power, or no cell: running on the battery, if there is one
    Charging,
    Charged,
    Fault
};

/// @brief Take the first reading, declare the resources and schedule the
/// periodic sample. Call after board_init() and before startNightMareESP().
void Battery_begin();

/// @brief Read the divider now and fold it into the average. The periodic job
/// calls this; so does waking from sleep, where the last reading is stale by
/// however long the panel slept.
/// @param reset Take the new reading as it is instead of averaging it in.
void Battery_sample(bool reset = false);

/// @brief False when the divider reads too low for a cell to be there at all --
/// the panel on USB with nothing fitted.
bool Battery_present();

/// @brief Smoothed cell voltage, in millivolts.
uint16_t Battery_millivolts();

/// @brief Estimated charge, 0-100. Meaningless while Battery_present() is false.
uint8_t Battery_percent();

/// @brief True at or below the level worth warning about, and not charging.
bool Battery_low();

/// @brief What the charger says it is doing, debounced.
ChargeState Battery_chargeState();

/// @brief True while the charger has input power: charging, charged or faulted.
bool Battery_externalPower();

/// @brief The charge state as the `battery_charge` resource spells it.
const char *Battery_chargeText(ChargeState state);

/// @brief Changes whenever the percentage or presence does.
uint32_t Battery_revision();
