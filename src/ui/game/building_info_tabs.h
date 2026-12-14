/*
 * Copyright (C) 2026 by the Widelands Development Team
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <https://www.gnu.org/licenses/>.
 *
 */

#ifndef WL_UI_GAME_BUILDING_INFO_TABS_H
#define WL_UI_GAME_BUILDING_INFO_TABS_H

#include <vector>

#include "logic/map_objects/tribes/building.h"
#include "logic/map_objects/tribes/production_program.h"
#include "logic/map_objects/tribes/productionsite.h"
#include "logic/widelands.h"
#include "ui/basic/box.h"
#include "ui/basic/icon.h"
#include "ui/basic/multilinetextarea.h"
#include "ui/basic/textarea.h"

class InteractiveBase;

/// Width of the content of the "Production" and "Upgrade" tabs.
constexpr int kBuildingInfoTabWidth = 400;

/**
 * Tab content showing what a production site makes and whether it can make it right now.
 *
 * At the top: the building's overall status, exactly as the label over the building on the map
 * (productivity or e.g. "Worker missing"), the stop / produce-indefinitely icon, and a message that
 * concerns the whole building (e.g. "Main Coal Vein Exhausted") when the game has one.
 *
 * Below: one row per way of producing a ware or worker: its inputs ("+" joins inputs that are all
 * needed, "/" separates alternatives), an arrow, the output and its stock against the economy
 * target. The state of each row is evaluated live: a row is dimmed when the building wouldn't make
 * it now, an input that is missing gets a red frame, and a ware the economy doesn't need shows
 * through its green stock.
 *
 * Every row is a separate widget so that a per-output control (e.g. off /
 * balanced by economy / always on) can be added to it later.
 */
class BuildingOutputsDisplay : public UI::Box {
public:
	BuildingOutputsDisplay(UI::Panel* parent,
	                       InteractiveBase& ibase,
	                       Widelands::ProductionSite& site);

	/// Whether the site has any outputs at all, i.e. whether the tab is worth showing.
	static bool has_outputs(const Widelands::ProductionSiteDescr& descr);

	void think() override;

	/// One way of producing an output: the inputs one production program consumes.
	struct Recipe {
		Widelands::WareWorker type;
		Widelands::DescriptionIndex output;
		Widelands::ProductionProgram::Groups inputs;
	};

private:
	struct InputIcon {
		UI::Icon* icon;
		size_t group;  ///< Index into the recipe's input groups
	};
	struct Row {
		Recipe recipe;
		std::vector<InputIcon> inputs;
		UI::Icon* output;
		UI::Textarea* name;
		UI::Textarea* stock;  ///< "stock/target", coloured like the stock menu
	};

	void add_section(const std::string& title, Widelands::WareWorker type);
	void open_economy_options(Widelands::WareWorker type);
	void add_row(const Recipe& recipe, int inputs_width, int max_inputs_width);
	void update_status();
	void update_rows();

	InteractiveBase& ibase_;
	Widelands::OPtr<Widelands::ProductionSite> site_;
	std::vector<Row> rows_;
	UI::MultilineTextarea* status_{nullptr};
	UI::Icon* status_icon_{nullptr};
	UI::MultilineTextarea* message_{nullptr};
	uint32_t last_update_{0U};
};

/**
 * Builds the richtext for the "Upgrade" tab: the upgrade chain around 'current' (previous level,
 * this building, next level) and what changes in costs, production and requirements when it is
 * enhanced. 'current' must be enhanceable, see building_can_be_enhanced().
 */
std::string building_upgrade_richtext(const Widelands::Player& player,
                                      const Widelands::BuildingDescr& current);

/// Whether 'descr' has a next level, i.e. whether the "Upgrade" tab is worth showing.
bool building_can_be_enhanced(const Widelands::TribeDescr& tribe,
                              const Widelands::BuildingDescr& descr);

/**
 * Richtext to append to a production site's tooltip in the build menu: a "Production" heading,
 * its inputs, an arrow and its outputs as icons, and then one line per later level of its upgrade
 * chain with that level's name and the outputs it adds. Returns an empty string for buildings
 * that are not production sites. The result is meant to be placed inside a paragraph.
 */
std::string building_production_tooltip(const Widelands::TribeDescr& tribe,
                                        const Widelands::BuildingDescr& descr);

#endif  // end of include guard: WL_UI_GAME_BUILDING_INFO_TABS_H
