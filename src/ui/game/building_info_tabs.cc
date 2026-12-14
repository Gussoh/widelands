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

#include "ui/game/building_info_tabs.h"

#include <algorithm>
#include <map>
#include <memory>
#include <set>

#include <SDL_timer.h>

#include "base/i18n.h"
#include "base/macros.h"
#include "base/string.h"
#include "economy/economy.h"
#include "economy/input_queue.h"
#include "graphic/style_manager.h"
#include "graphic/text_layout.h"
#include "logic/map_objects/tribes/militarysite.h"
#include "logic/map_objects/tribes/tribe_descr.h"
#include "logic/map_objects/tribes/ware_descr.h"
#include "logic/map_objects/tribes/warehouse.h"
#include "logic/map_objects/tribes/worker_descr.h"
#include "logic/player.h"
#include "ui/basic/button.h"
#include "ui/game/economy_options_window.h"
#include "ui/game/waresdisplay.h"
#include "ui/wui/interactive_base.h"

namespace {

constexpr int kRowIconSize = 32;
constexpr int kRowSpacing = 4;
constexpr int kStockWidth = 90;
constexpr int kStatusIconSize = 24;
constexpr const char* const kImgStopped = "images/ui_basic/stop.png";
constexpr const char* const kImgInfinite = "images/wui/menus/infinity.png";
constexpr uint32_t kUpdateIntervalMs = 1000;

const UI::BuildingStatisticsStyleInfo& colors() {
	return g_style_manager->building_statistics_style();
}

/// Textarea::set_style_override() keeps a pointer, so the styles need to outlive the widgets.
const UI::FontStyleInfo& colored_font(UI::FontStyle base, const RGBColor& color) {
	static std::map<std::pair<UI::FontStyle, std::string>, std::unique_ptr<UI::FontStyleInfo>> cache;
	std::unique_ptr<UI::FontStyleInfo>& entry = cache[std::make_pair(base, color.hex_value())];
	if (entry == nullptr) {
		entry = std::make_unique<UI::FontStyleInfo>(g_style_manager->font_style(base));
		entry->set_color(color);
	}
	return *entry;
}

/// Amount stored in the economy's warehouses, the same count the economy targets refer to.
Widelands::Quantity warehouse_stock(const Widelands::Economy& economy,
                                    Widelands::WareWorker type,
                                    Widelands::DescriptionIndex index) {
	Widelands::Quantity result = 0;
	for (const Widelands::Warehouse* wh : economy.warehouses()) {
		result +=
		   type == Widelands::wwWARE ? wh->get_wares().stock(index) : wh->get_workers().stock(index);
	}
	return result;
}

}  // namespace

/*
 * ========================================================================
 *                              Outputs tab
 * ========================================================================
 */

namespace {

constexpr int kInputIconSize = 20;
constexpr int kSeparatorWidth = 12;
constexpr int kAmountWidth = 20;
constexpr int kArrowWidth = 20;
constexpr int kEconomyButtonSize = 24;
constexpr int kStatusFontSize = 18;
constexpr const char* const kImgEconomy = "images/wui/stats/genstats_nrwares.png";
constexpr const char* const kImgArrow = "images/richtext/arrow-right.png";

using ItemKey = std::pair<Widelands::WareWorker, Widelands::DescriptionIndex>;

/// The label font, enlarged for the status line at the top of the tab.
const UI::FontStyleInfo& status_font() {
	static std::unique_ptr<UI::FontStyleInfo> font;
	if (font == nullptr) {
		font =
		   std::make_unique<UI::FontStyleInfo>(g_style_manager->font_style(UI::FontStyle::kWuiLabel));
		font->set_size(kStatusFontSize);
	}
	return *font;
}

/// Position of each ware or worker in the tribe's display order, so that the rows are sorted
/// like the stock menus.
std::map<ItemKey, size_t> display_order(const Widelands::TribeDescr& tribe) {
	std::map<ItemKey, size_t> result;
	size_t position = 0;
	for (const auto& column : tribe.wares_order()) {
		for (Widelands::DescriptionIndex di : column) {
			result[std::make_pair(Widelands::wwWARE, di)] = position++;
		}
	}
	for (const auto& column : tribe.workers_order()) {
		for (Widelands::DescriptionIndex di : column) {
			result[std::make_pair(Widelands::wwWORKER, di)] = position++;
		}
	}
	return result;
}

/// Every distinct way the building produces each of its outputs, taken from its production
/// programs. Outputs that no program produces directly (e.g. logs, which the woodcutter collects
/// outside) get a recipe without inputs.
std::vector<BuildingOutputsDisplay::Recipe>
collect_recipes(const Widelands::ProductionSiteDescr& descr, const Widelands::TribeDescr& tribe) {
	using Recipe = BuildingOutputsDisplay::Recipe;
	std::vector<Recipe> result;
	auto add = [&result](Widelands::WareWorker type, Widelands::DescriptionIndex output,
	                     const Widelands::ProductionProgram::Groups& inputs) {
		for (const Recipe& recipe : result) {
			if (recipe.type == type && recipe.output == output && recipe.inputs == inputs) {
				return;  // e.g. the two identical iron programs of the smelting works
			}
		}
		result.push_back(Recipe{type, output, inputs});
	};
	for (const auto& program : descr.programs()) {
		for (const auto& ware : program.second->produced_wares()) {
			add(Widelands::wwWARE, ware.first, program.second->consumed_wares_workers());
		}
		for (const auto& worker : program.second->recruited_workers()) {
			add(Widelands::wwWORKER, worker.first, program.second->consumed_wares_workers());
		}
	}
	auto add_if_missing = [&result, &add](
	                         Widelands::WareWorker type, Widelands::DescriptionIndex output) {
		for (const Recipe& recipe : result) {
			if (recipe.type == type && recipe.output == output) {
				return;
			}
		}
		add(type, output, Widelands::ProductionProgram::Groups());
	};
	for (Widelands::DescriptionIndex ware : descr.output_ware_types()) {
		add_if_missing(Widelands::wwWARE, ware);
	}
	for (Widelands::DescriptionIndex worker : descr.output_worker_types()) {
		add_if_missing(Widelands::wwWORKER, worker);
	}

	// Some programs only repeat the work of another one without consuming anything themselves
	// (e.g. a mine digs several times per snack). Only keep such an input-less recipe when it is
	// the only one for its output.
	auto has_recipe_with_inputs = [&result](const Recipe& r) {
		return std::any_of(result.begin(), result.end(), [&r](const Recipe& other) {
			return other.type == r.type && other.output == r.output && !other.inputs.empty();
		});
	};
	result.erase(std::remove_if(result.begin(), result.end(),
	                            [&has_recipe_with_inputs](const Recipe& r) {
		                            return r.inputs.empty() && has_recipe_with_inputs(r);
	                            }),
	             result.end());

	const std::map<ItemKey, size_t> order = display_order(tribe);
	auto position = [&order](const Recipe& recipe) {
		const auto it = order.find(std::make_pair(recipe.type, recipe.output));
		return it == order.end() ? order.size() : it->second;
	};
	std::stable_sort(result.begin(), result.end(), [&position](const Recipe& a, const Recipe& b) {
		return position(a) < position(b);
	});
	return result;
}

/// Width of the inputs part of a row, so that all arrows can be lined up.
int inputs_width(const Widelands::ProductionProgram::Groups& groups) {
	int width = 0;
	for (size_t g = 0; g < groups.size(); ++g) {
		if (g > 0) {
			width += kSeparatorWidth;  // "+"
		}
		if (groups[g].second > 1) {
			width += kAmountWidth;  // e.g. "2×"
		}
		const int alternatives = static_cast<int>(groups[g].first.size());
		width += alternatives * kInputIconSize + (alternatives - 1) * kSeparatorWidth;  // "/"
	}
	return width;
}

const Widelands::MapObjectDescr& item_descr(const Widelands::TribeDescr& tribe,
                                            Widelands::WareWorker type,
                                            Widelands::DescriptionIndex index) {
	if (type == Widelands::wwWARE) {
		return *tribe.get_ware_descr(index);
	}
	return *tribe.get_worker_descr(index);
}

/// How many of the given ware or worker are in the site's input queue for it.
Widelands::Quantity filled(const Widelands::ProductionSite& site,
                           Widelands::WareWorker type,
                           Widelands::DescriptionIndex index) {
	for (const Widelands::InputQueue* queue : site.inputqueues()) {
		if (queue->get_index() == index && queue->get_type() == type) {
			return queue->get_filled();
		}
	}
	return 0;
}

}  // namespace

bool BuildingOutputsDisplay::has_outputs(const Widelands::ProductionSiteDescr& descr) {
	return !descr.output_ware_types().empty() || !descr.output_worker_types().empty();
}

BuildingOutputsDisplay::BuildingOutputsDisplay(UI::Panel* parent,
                                               InteractiveBase& ibase,
                                               Widelands::ProductionSite& site)
   : UI::Box(parent, UI::PanelStyle::kWui, "outputs_box", 0, 0, UI::Box::Vertical),
     ibase_(ibase),
     site_(&site) {
	set_inner_spacing(kRowSpacing);

	// Overall status, exactly as on the map, and the stop / produce indefinitely indicator
	UI::Box* status_box =
	   new UI::Box(this, UI::PanelStyle::kWui, "status_box", 0, 0, UI::Box::Horizontal);
	status_ = new UI::MultilineTextarea(
	   status_box, "status", 0, 0, kBuildingInfoTabWidth - kStatusIconSize - 16, 0,
	   UI::PanelStyle::kWui, "", UI::Align::kLeft, UI::MultilineTextarea::ScrollMode::kNoScrolling);
	status_icon_ = new UI::Icon(status_box, UI::PanelStyle::kWui, "status_icon", 0, 0,
	                            kStatusIconSize, kStatusIconSize, nullptr);
	status_icon_->set_handle_mouse(true);  // for the tooltip
	status_box->add(status_, UI::Box::Resizing::kExpandBoth);
	status_box->add(status_icon_, UI::Box::Resizing::kAlign, UI::Align::kCenter);
	status_box->add_space(8);
	add(status_box, UI::Box::Resizing::kFullSize);

	// A message about the whole building, e.g. "Main Coal Vein Exhausted"
	message_ = new UI::MultilineTextarea(this, "message", 0, 0, kBuildingInfoTabWidth, 0,
	                                     UI::PanelStyle::kWui, "", UI::Align::kLeft,
	                                     UI::MultilineTextarea::ScrollMode::kNoScrolling);
	add(message_, UI::Box::Resizing::kFullSize);
	message_->set_visible(false);

	const std::vector<Recipe> recipes = collect_recipes(site.descr(), site.owner().tribe());
	int max_inputs_width = 0;
	for (const Recipe& recipe : recipes) {
		max_inputs_width = std::max(max_inputs_width, inputs_width(recipe.inputs));
	}
	bool wares_section = false;
	bool workers_section = false;
	for (const Recipe& recipe : recipes) {
		if (recipe.type == Widelands::wwWARE && !wares_section) {
			add_section(_("Wares"), Widelands::wwWARE);
			wares_section = true;
		} else if (recipe.type == Widelands::wwWORKER && !workers_section) {
			add_section(_("Workers"), Widelands::wwWORKER);
			workers_section = true;
		}
		add_row(recipe, inputs_width(recipe.inputs), max_inputs_width);
	}
	add_space(kRowSpacing * 2);

	update_status();
	update_rows();
	set_thinks(true);
}

void BuildingOutputsDisplay::add_section(const std::string& title, Widelands::WareWorker type) {
	// The section title on the left and a "Stock" column heading above the stock numbers, so
	// that the numbers are not mistaken for the amount produced. The economy button next to it
	// opens the economy options, where the targets after the "/" are set.
	UI::Box* header =
	   new UI::Box(this, UI::PanelStyle::kWui, "section_header", 0, 0, UI::Box::Horizontal);
	UI::Textarea* heading = new UI::Textarea(
	   header, UI::PanelStyle::kWui, "section_heading", UI::FontStyle::kWuiInfoPanelHeading, title);
	UI::Button* economy = new UI::Button(
	   header, "configure_economy", 0, 0, kEconomyButtonSize, kEconomyButtonSize,
	   UI::ButtonStyle::kWuiSecondary, g_image_cache->get(kImgEconomy),
	   _("Configure this building’s economy"));
	economy->sigclicked.connect([this, type]() { open_economy_options(type); });
	UI::Textarea* stock_heading =
	   new UI::Textarea(header, UI::PanelStyle::kWui, "stock_heading",
	                    UI::FontStyle::kWuiInfoPanelHeading, _("Stock"), UI::Align::kRight);
	header->add(heading, UI::Box::Resizing::kAlign, UI::Align::kCenter);
	header->add_inf_space();
	header->add(economy, UI::Box::Resizing::kAlign, UI::Align::kCenter);
	header->add_space(6);
	header->add(stock_heading, UI::Box::Resizing::kAlign, UI::Align::kCenter);
	header->add_space(8);

	add_space(kRowSpacing * 2);
	add(header, UI::Box::Resizing::kFullSize);
}

void BuildingOutputsDisplay::open_economy_options(Widelands::WareWorker type) {
	Widelands::ProductionSite* site = site_.get(ibase_.egbase());
	if (site == nullptr) {
		return;
	}
	EconomyOptionsWindow::create(&ibase_, ibase_.egbase().mutable_descriptions(), site->base_flag(),
	                             type, ibase_.can_act(site->owner().player_number()));
}

void BuildingOutputsDisplay::add_row(const Recipe& recipe, int inputs_width, int max_inputs_width) {
	Widelands::ProductionSite* site = site_.get(ibase_.egbase());
	assert(site != nullptr);
	const Widelands::TribeDescr& tribe = site->owner().tribe();

	UI::Box* row = new UI::Box(this, UI::PanelStyle::kWui,
	                           format("output_row_%u", static_cast<unsigned>(rows_.size())), 0, 0,
	                           UI::Box::Horizontal);
	Row result{recipe, {}, nullptr, nullptr, nullptr};

	// Plain symbols and digits, no translation needed
	auto separator = [row](const std::string& text, int width) {
		UI::Textarea* sep = new UI::Textarea(row, UI::PanelStyle::kWui, "separator",
		                                     UI::FontStyle::kWuiInfoPanelHeading, 0, 0, width,
		                                     kInputIconSize, text, UI::Align::kCenter);
		sep->set_fixed_width(width);
		row->add(sep, UI::Box::Resizing::kAlign, UI::Align::kCenter);
	};

	// Inputs, right-aligned so that the arrows of all rows line up
	row->add_space(max_inputs_width - inputs_width);
	for (size_t g = 0; g < recipe.inputs.size(); ++g) {
		if (g > 0) {
			separator("+", kSeparatorWidth);
		}
		if (recipe.inputs[g].second > 1) {
			separator(std::to_string(static_cast<int>(recipe.inputs[g].second)) + "×", kAmountWidth);
		}
		bool first = true;
		for (const auto& input : recipe.inputs[g].first) {
			if (!first) {
				separator("/", kSeparatorWidth);
			}
			first = false;
			const Widelands::MapObjectDescr& descr = item_descr(tribe, input.second, input.first);
			UI::Icon* icon = new UI::Icon(
			   row, UI::PanelStyle::kWui, "input", 0, 0, kInputIconSize, kInputIconSize, descr.icon());
			icon->set_handle_mouse(true);  // Icons ignore the mouse by default, which hides tooltips
			icon->set_tooltip(descr.descname());
			row->add(icon, UI::Box::Resizing::kAlign, UI::Align::kCenter);
			result.inputs.push_back(InputIcon{icon, g});
		}
	}
	row->add_space(4);
	if (recipe.inputs.empty()) {
		row->add_space(kArrowWidth);  // Keep the output icons in line with the other rows
	} else {
		// Never greyed out: the output and its name show whether the row is active, and a grey
		// arrow is hard to see on the window background.
		row->add(new UI::Icon(row, UI::PanelStyle::kWui, "arrow", 0, 0, kArrowWidth, kArrowWidth,
		                      g_image_cache->get(kImgArrow)),
		         UI::Box::Resizing::kAlign, UI::Align::kCenter);
	}
	row->add_space(4);

	const Widelands::MapObjectDescr& out = item_descr(tribe, recipe.type, recipe.output);
	result.output =
	   new UI::Icon(row, UI::PanelStyle::kWui, "icon", 0, 0, kRowIconSize, kRowIconSize, out.icon());
	result.output->set_handle_mouse(true);
	result.output->set_tooltip(out.descname());
	result.name =
	   new UI::Textarea(row, UI::PanelStyle::kWui, "name", UI::FontStyle::kWuiLabel, out.descname());
	result.stock = new UI::Textarea(row, UI::PanelStyle::kWui, "stock", UI::FontStyle::kWuiLabel, 0,
	                                0, kStockWidth, kRowIconSize, "", UI::Align::kRight);
	result.stock->set_fixed_width(kStockWidth);
	result.stock->set_handle_mouse(true);  // for the tooltip

	row->add(result.output, UI::Box::Resizing::kAlign, UI::Align::kCenter);
	row->add_space(8);
	row->add(result.name, UI::Box::Resizing::kAlign, UI::Align::kCenter);
	row->add_inf_space();
	row->add(result.stock, UI::Box::Resizing::kAlign, UI::Align::kCenter);
	row->add_space(8);  // Keep the numbers off the window edge
	row->set_desired_size(kBuildingInfoTabWidth, kRowIconSize);

	add(row, UI::Box::Resizing::kFullSize);
	rows_.push_back(result);
}

void BuildingOutputsDisplay::think() {
	const uint32_t now = SDL_GetTicks();
	if (now - last_update_ >= kUpdateIntervalMs) {
		update_status();
		update_rows();
	}
	UI::Box::think();
}

void BuildingOutputsDisplay::update_status() {
	Widelands::ProductionSite* site = site_.get(ibase_.egbase());
	if (site == nullptr) {
		return;
	}
	const bool stopped = site->is_stopped();

	// Same text and colours as the label over the building on the map, but larger: it is the
	// headline of the tab.
	const std::string status = as_richtext(
	   as_paragraph_style(UI::ParagraphStyle::kWuiText,
	                      status_font().as_font_tag(site->update_and_get_statistics_string())));
	if (status != status_->get_text()) {
		status_->set_text(status);
	}

	// Same icons and tooltips as the stop/infinite buttons in the bottom bar
	if (stopped) {
		status_icon_->set_icon(g_image_cache->get(kImgStopped));
		status_icon_->set_tooltip(_("Stopped"));
	} else if (site->infinite_production()) {
		status_icon_->set_icon(g_image_cache->get(kImgInfinite));
		status_icon_->set_tooltip(_("Produce indefinitely regardless of the economy’s needs"));
	} else {
		status_icon_->set_icon(nullptr);
		status_icon_->set_tooltip("");
	}

	// Only messages about the whole building. Messages about a single ware ("… is missing",
	// "… the economy doesn’t need …") change with every production attempt, and the rows already
	// show them.
	const Widelands::ProductionSiteDescr& descr = site->descr();
	const std::string& result = site->production_result();
	const bool building_wide =
	   !result.empty() &&
	   ((!descr.out_of_resource_heading().empty() && result == descr.out_of_resource_heading()) ||
	    (!descr.resource_not_needed_message().empty() &&
	     result == descr.resource_not_needed_message()) ||
	    result == _("Can’t find any more resources!"));
	const std::string message =
	   stopped || !building_wide ?
	      std::string() :
	      as_richtext(
	         as_paragraph_style(UI::ParagraphStyle::kWuiText,
	                            g_style_manager->font_style(UI::FontStyle::kWuiInfoPanelParagraph)
	                               .as_font_tag(richtext_escape(result))));
	if (message != message_->get_text()) {
		message_->set_text(message);
		message_->set_visible(!message.empty());
	}
}

void BuildingOutputsDisplay::update_rows() {
	last_update_ = SDL_GetTicks();
	Widelands::ProductionSite* site = site_.get(ibase_.egbase());
	if (site == nullptr) {
		return;
	}
	const bool stopped = site->is_stopped();
	const bool infinite = site->infinite_production();
	const bool can_work = site->can_start_working();
	const RGBColor& missing_color = colors().alternative_low_color();
	const UI::FontStyleInfo& active_font = colored_font(
	   UI::FontStyle::kWuiLabel, g_style_manager->font_style(UI::FontStyle::kWuiLabel).color());
	const UI::FontStyleInfo& inactive_font =
	   colored_font(UI::FontStyle::kWuiLabel,
		             g_style_manager->font_style(UI::FontStyle::kWuiInfoPanelHeading).color());

	for (Row& row : rows_) {
		const Recipe& recipe = row.recipe;

		// Which input groups can't be served from what is in the building right now
		std::vector<bool> missing(recipe.inputs.size(), false);
		bool any_missing = false;
		for (size_t g = 0; g < recipe.inputs.size(); ++g) {
			Widelands::Quantity available = 0;
			for (const auto& input : recipe.inputs[g].first) {
				available += filled(*site, input.second, input.first);
			}
			missing[g] = available < recipe.inputs[g].second;
			any_missing = any_missing || missing[g];
		}

		// Whether the building would make this now. Evaluated live, so it is never out of date,
		// e.g. right after loading a game.
		Widelands::Economy* economy = site->get_economy(recipe.type);
		const bool needed =
		   economy == nullptr || economy->needs_ware_or_worker(recipe.output, &site->base_flag());
		const bool active = !stopped && can_work && !any_missing && (needed || infinite);

		for (InputIcon& input : row.inputs) {
			if (missing[input.group]) {
				input.icon->set_frame(missing_color);
				input.icon->set_grey_out(false);
			} else {
				input.icon->set_no_frame();
				input.icon->set_grey_out(!active);
			}
		}
		row.output->set_grey_out(!active);
		row.name->set_style_override(active ? active_font : inactive_font);

		// Stock against the economy target
		if (economy == nullptr || economy->warehouses().empty()) {
			// Not connected to a warehouse: there is no stock to show
			row.stock->set_text("");
			row.stock->set_tooltip("");
			continue;
		}
		const Widelands::Quantity stock = warehouse_stock(*economy, recipe.type, recipe.output);
		const Widelands::Quantity target = economy->target_quantity(recipe.output).permanent;
		if (target == 0 || target == Widelands::kInvalidWare) {
			// No economy target for this ware (kInvalidWare = target is never checked)
			row.stock->set_text(std::to_string(stock));
			row.stock->set_style_override(active_font);
			row.stock->set_tooltip(recipe.type == Widelands::wwWARE ? _("Wares in warehouses") :
			                                                          _("Workers in warehouses"));
			continue;
		}
		const bool infinite_target = target == Widelands::kEconomyTargetInfinity;
		row.stock->set_text(
		   format(_("%1%/%2%"), stock, infinite_target ? std::string("∞") : std::to_string(target)));
		// Same colours and explanations as the stock menu's "Evaluate" mode
		if (infinite_target || stock < target) {
			row.stock->set_style_override(
			   colored_font(UI::FontStyle::kWuiLabel, colors().alternative_low_color()));
			row.stock->set_tooltip(_("Stock is lower than the target"));
		} else if (stock == target) {
			row.stock->set_style_override(
			   colored_font(UI::FontStyle::kWuiLabel, colors().alternative_medium_color()));
			row.stock->set_tooltip(_("Stock is equal to the target"));
		} else {
			row.stock->set_style_override(
			   colored_font(UI::FontStyle::kWuiLabel, colors().alternative_high_color()));
			row.stock->set_tooltip(_("Stock is higher than the target"));
		}
	}
}

/*
 * ========================================================================
 *                              Upgrade tab
 * ========================================================================
 */

namespace {

using Counts = std::map<Widelands::DescriptionIndex, Widelands::Quantity>;

/// The changes between two neighbouring levels of an upgrade chain.
struct LevelDiff {
	std::set<Widelands::DescriptionIndex> new_ware_outputs;
	std::set<Widelands::DescriptionIndex> new_worker_outputs;
	std::set<Widelands::DescriptionIndex> lost_ware_outputs;
	std::set<Widelands::DescriptionIndex> lost_worker_outputs;
	std::set<Widelands::DescriptionIndex> new_inputs;
	std::set<Widelands::DescriptionIndex> dropped_inputs;
	Counts additional_workers;
	// Military
	Widelands::Quantity soldiers_from{0U};
	Widelands::Quantity soldiers_to{0U};
	uint32_t conquers_from{0U};
	uint32_t conquers_to{0U};
};

template <typename Set>
std::set<Widelands::DescriptionIndex> set_difference(const Set& a, const Set& b) {
	std::set<Widelands::DescriptionIndex> result;
	for (Widelands::DescriptionIndex i : a) {
		if (b.count(i) == 0u) {
			result.insert(i);
		}
	}
	return result;
}

std::set<Widelands::DescriptionIndex> keys(const Widelands::BillOfMaterials& bom) {
	std::set<Widelands::DescriptionIndex> result;
	for (const auto& entry : bom) {
		result.insert(entry.first);
	}
	return result;
}

Counts counts(const Widelands::BillOfMaterials& bom) {
	Counts result;
	for (const auto& entry : bom) {
		result[entry.first] += entry.second;
	}
	return result;
}

LevelDiff compute_diff(const Widelands::BuildingDescr& from, const Widelands::BuildingDescr& to) {
	LevelDiff diff;
	upcast(const Widelands::ProductionSiteDescr, ps_from, &from);
	upcast(const Widelands::ProductionSiteDescr, ps_to, &to);
	static const Widelands::ProductionSiteDescr::Output kNoOutput;
	static const Widelands::BillOfMaterials kNoMaterials;

	const auto& from_wares = ps_from != nullptr ? ps_from->output_ware_types() : kNoOutput;
	const auto& to_wares = ps_to != nullptr ? ps_to->output_ware_types() : kNoOutput;
	const auto& from_workers = ps_from != nullptr ? ps_from->output_worker_types() : kNoOutput;
	const auto& to_workers = ps_to != nullptr ? ps_to->output_worker_types() : kNoOutput;
	diff.new_ware_outputs = set_difference(to_wares, from_wares);
	diff.lost_ware_outputs = set_difference(from_wares, to_wares);
	diff.new_worker_outputs = set_difference(to_workers, from_workers);
	diff.lost_worker_outputs = set_difference(from_workers, to_workers);

	const auto from_inputs = keys(ps_from != nullptr ? ps_from->input_wares() : kNoMaterials);
	const auto to_inputs = keys(ps_to != nullptr ? ps_to->input_wares() : kNoMaterials);
	diff.new_inputs = set_difference(to_inputs, from_inputs);
	diff.dropped_inputs = set_difference(from_inputs, to_inputs);

	const Counts from_positions =
	   counts(ps_from != nullptr ? ps_from->working_positions() : kNoMaterials);
	for (const auto& [index, amount] :
	     counts(ps_to != nullptr ? ps_to->working_positions() : kNoMaterials)) {
		const auto it = from_positions.find(index);
		const Widelands::Quantity before = it == from_positions.end() ? 0 : it->second;
		if (amount > before) {
			diff.additional_workers[index] = amount - before;
		}
	}

	upcast(const Widelands::MilitarySiteDescr, ms_from, &from);
	upcast(const Widelands::MilitarySiteDescr, ms_to, &to);
	if (ms_from != nullptr && ms_to != nullptr) {
		diff.soldiers_from = ms_from->get_max_number_of_soldiers();
		diff.soldiers_to = ms_to->get_max_number_of_soldiers();
	}
	diff.conquers_from = from.get_conquers();
	diff.conquers_to = to.get_conquers();
	return diff;
}

std::string font(UI::FontStyle style, const std::string& txt) {
	return g_style_manager->font_style(style).as_font_tag(txt);
}

/// An icon followed by its name, for use inside a paragraph.
std::string inline_item(const std::string& icon_filename, const std::string& label) {
	return format("<img src=\"%s\" width=22><space gap=4>%s", icon_filename,
	              font(UI::FontStyle::kWuiLabel, label));
}

std::string ware_item(const Widelands::TribeDescr& tribe, Widelands::DescriptionIndex i) {
	const Widelands::WareDescr* w = tribe.get_ware_descr(i);
	return inline_item(w->icon_filename(), richtext_escape(w->descname()));
}

std::string worker_item(const Widelands::TribeDescr& tribe,
                        Widelands::DescriptionIndex i,
                        Widelands::Quantity amount = 1) {
	const Widelands::WorkerDescr* w = tribe.get_worker_descr(i);
	// Plain digits and the multiplication sign need no translation
	return inline_item(
	   w->icon_filename(), (amount > 1 ? std::to_string(amount) + "×<space gap=2>" : std::string()) +
	                          richtext_escape(w->descname()));
}

/// "Conquer range:" as already translated for the building help in the encyclopedia. Looked up
/// in that text domain instead of adding a new string to the "widelands" catalog. Called via
/// i18n::translate rather than _() so that xgettext does not copy it into "widelands".
std::string conquer_range_label() {
	i18n::Textdomain td("tribes_encyclopedia");
	return i18n::translate("Conquer range:");
}

/// Green "+" for something gained, red "−" for something lost.
std::string sign(bool added) {
	return font(UI::FontStyle::kWuiLabel,
	            StyleManager::color_tag(
	               added ? "+" : "−", added ? colors().high_color() : colors().low_color())) +
	       "<space gap=4>";
}

/// A labelled line: the label in a narrow left column, the content to its right.
std::string labelled_line(const std::string& label, const std::string& content) {
	return format("<div width=100%%><div width=36%%><p><vspace gap=4>%s</p></div>"
	              "<div width=64%%><p valign=center spacing=4>%s</p></div></div>",
	              font(UI::FontStyle::kWuiInfoPanelParagraph, richtext_escape(label)), content);
}

/// Like labelled_line(), but 'block' is a sequence of divs (e.g. ware tiles), not inline content.
/// 'label_gap' vertically aligns the label with the first row of the block.
std::string labelled_block(const std::string& label, const std::string& block, int label_gap = 12) {
	return format("<div width=100%%><div width=36%%><p><vspace gap=%d>%s</p></div>"
	              "<div width=64%%>%s</div></div>",
	              label_gap, font(UI::FontStyle::kWuiInfoPanelParagraph, richtext_escape(label)),
	              block);
}

/// Lays out items in a two-column grid so that no item is split across lines.
std::string labelled_items(const std::string& label, const std::vector<std::string>& items) {
	const char* const cell_width = items.size() == 1 ? "100%" : "50%";
	std::string grid;
	for (const std::string& item : items) {
		grid += format("<div width=%s><p valign=center>%s</p></div>", cell_width, item);
	}
	return labelled_block(label, grid, 4);
}

std::string section_heading(const std::string& title) {
	return format("<p><vspace gap=10>%s</p><p><vspace gap=2></p>",
	              font(UI::FontStyle::kWuiInfoPanelHeading, richtext_escape(title)));
}

std::string plain(const std::string& txt) {
	return font(UI::FontStyle::kWuiLabel, txt);
}

/// "2 → 5", with the new value green if it grew and red if it shrank. Numbers only, no text.
std::string change_item(uint32_t from, uint32_t to) {
	const RGBColor& color = to > from ? colors().high_color() : colors().low_color();
	return plain(std::to_string(from) + "<space gap=6>→<space gap=6>" +
	             StyleManager::color_tag(std::to_string(to), color));
}

/// Renders what changes when going from one level to the next. Empty if nothing changes.
std::string diff_richtext(const Widelands::TribeDescr& tribe, const LevelDiff& diff) {
	std::string result;

	std::vector<std::string> outputs;
	for (Widelands::DescriptionIndex i : diff.new_ware_outputs) {
		outputs.push_back(sign(true) + ware_item(tribe, i));
	}
	for (Widelands::DescriptionIndex i : diff.new_worker_outputs) {
		outputs.push_back(sign(true) + worker_item(tribe, i));
	}
	for (Widelands::DescriptionIndex i : diff.lost_ware_outputs) {
		outputs.push_back(sign(false) + ware_item(tribe, i));
	}
	for (Widelands::DescriptionIndex i : diff.lost_worker_outputs) {
		outputs.push_back(sign(false) + worker_item(tribe, i));
	}
	if (!outputs.empty()) {
		result += labelled_items(_("Production"), outputs);
	}

	std::vector<std::string> inputs;
	if (diff.new_inputs.size() == 1 && diff.dropped_inputs.size() == 1) {
		// A straight replacement, e.g. "Snack → Meal"
		inputs.push_back(ware_item(tribe, *diff.dropped_inputs.begin()) + "<space gap=6>" +
		                 plain("→") + "<space gap=6>" + ware_item(tribe, *diff.new_inputs.begin()));
	} else {
		for (Widelands::DescriptionIndex i : diff.new_inputs) {
			inputs.push_back(sign(true) + ware_item(tribe, i));
		}
		for (Widelands::DescriptionIndex i : diff.dropped_inputs) {
			inputs.push_back(sign(false) + ware_item(tribe, i));
		}
	}
	if (!inputs.empty()) {
		// Same name as the inputs tab of the building window
		result += labelled_items(_("Wares"), inputs);
	}

	if (!diff.additional_workers.empty()) {
		std::vector<std::string> workers;
		for (const auto& [index, amount] : diff.additional_workers) {
			workers.push_back(sign(true) + worker_item(tribe, index, amount));
		}
		result += labelled_items(_("Workers"), workers);
	}

	if (diff.soldiers_from != diff.soldiers_to) {
		result += labelled_line(_("Soldiers"), change_item(diff.soldiers_from, diff.soldiers_to));
	}
	if (diff.conquers_from != diff.conquers_to) {
		result +=
		   labelled_line(conquer_range_label(), change_item(diff.conquers_from, diff.conquers_to));
	}
	return result;
}

/// One cell of the chain strip at the top of the tab. The current building is shown in the
/// regular (yellow) label colour, its neighbours in the muted grey of the section headings.
std::string chain_cell(const Widelands::BuildingDescr& descr, bool highlighted) {
	return format("<div width=30%% padding=4><p align=center><img src=\"%s\" width=48>"
	              "</p><p align=center>%s</p></div>",
	              descr.icon_filename(),
	              font(highlighted ? UI::FontStyle::kWuiLabel : UI::FontStyle::kWuiInfoPanelHeading,
	                   richtext_escape(descr.descname())));
}

std::string chain_arrow() {
	return "<div width=5%><p align=center><vspace gap=24>"
	       "<img src=\"images/richtext/arrow-right.png\"></p></div>";
}

std::string empty_cell() {
	return "<div width=30%><p></p></div>";
}

const Widelands::BuildingDescr* level(const Widelands::TribeDescr& tribe,
                                      Widelands::DescriptionIndex index) {
	if (index == Widelands::INVALID_INDEX || !tribe.has_building(index)) {
		return nullptr;
	}
	return tribe.get_building_descr(index);
}

/// A ware or worker icon for the build menu tooltip.
std::string tooltip_icon(const std::string& icon_filename) {
	return format("<img src=\"%s\" width=24>", icon_filename);
}

/// Inputs, an arrow and outputs of 'descr' as a row of icons, or "" if it produces nothing.
/// Without inputs, only the outputs are shown.
std::string production_icons(const Widelands::TribeDescr& tribe,
                             const Widelands::BuildingDescr& descr) {
	const auto* site = dynamic_cast<const Widelands::ProductionSiteDescr*>(&descr);
	if (site == nullptr ||
	    (site->output_ware_types().empty() && site->output_worker_types().empty())) {
		return std::string();
	}
	std::string result;
	for (const Widelands::WareAmount& input : site->input_wares()) {
		result += tooltip_icon(tribe.get_ware_descr(input.first)->icon_filename());
	}
	for (const Widelands::WareAmount& input : site->input_workers()) {
		result += tooltip_icon(tribe.get_worker_descr(input.first)->icon_filename());
	}
	// No arrow for buildings without inputs (e.g. a woodcutter): nothing turns into the outputs.
	if (!result.empty()) {
		result += "<space gap=4><img src=\"images/richtext/arrow-right.png\"><space gap=4>";
	}
	for (Widelands::DescriptionIndex output : site->output_ware_types()) {
		result += tooltip_icon(tribe.get_ware_descr(output)->icon_filename());
	}
	for (Widelands::DescriptionIndex output : site->output_worker_types()) {
		result += tooltip_icon(tribe.get_worker_descr(output)->icon_filename());
	}
	return result;
}

}  // namespace

bool building_can_be_enhanced(const Widelands::TribeDescr& tribe,
                              const Widelands::BuildingDescr& descr) {
	return level(tribe, descr.enhancement()) != nullptr;
}

std::string building_upgrade_richtext(const Widelands::Player& player,
                                      const Widelands::BuildingDescr& current) {
	const Widelands::TribeDescr& tribe = player.tribe();
	const Widelands::BuildingDescr* previous = level(tribe, current.enhanced_from());
	const Widelands::BuildingDescr* next = level(tribe, current.enhancement());
	assert(next != nullptr);

	std::string result;

	// Chain strip: previous → current → next
	result += "<div width=100%>";
	result += previous != nullptr ? chain_cell(*previous, false) : empty_cell();
	result += previous != nullptr ? chain_arrow() : "<div width=5%><p></p></div>";
	result += chain_cell(current, true);
	result += chain_arrow();
	result += chain_cell(*next, false);
	result += "</div>";

	// What changes with the enhancement. Same heading as the enhance button's tooltip.
	result += section_heading(format(_("Enhance to %s"), next->descname()));
	result += labelled_block(
	   _("Construction costs:"), waremap_to_richtext(tribe, next->enhancement_cost()));
	result += diff_richtext(tribe, compute_diff(current, *next));

	result += "<p><vspace gap=8></p>";

	return as_richtext(result);
}

std::string building_production_tooltip(const Widelands::TribeDescr& tribe,
                                        const Widelands::BuildingDescr& descr) {
	const auto* site = dynamic_cast<const Widelands::ProductionSiteDescr*>(&descr);
	if (site == nullptr) {
		return std::string();
	}
	const UI::FontStyleInfo& heading =
	   g_style_manager->ware_info_style(UI::WareInfoStyle::kNormal).header_font();

	std::string result;
	const std::string icons = production_icons(tribe, descr);
	if (!icons.empty()) {
		result += "<br>" + icons;
	}

	// Each later level of the upgrade chain: its name and only the outputs it adds to the levels
	// before it, so that the tooltip stays short.
	std::set<Widelands::DescriptionIndex> known_wares(
	   site->output_ware_types().begin(), site->output_ware_types().end());
	std::set<Widelands::DescriptionIndex> known_workers(
	   site->output_worker_types().begin(), site->output_worker_types().end());
	// Upgrade chains are short; the limit only guards against a malformed cyclic chain.
	constexpr int kMaxLevels = 8;
	int levels = 0;
	for (const Widelands::BuildingDescr* next = level(tribe, descr.enhancement());
	     next != nullptr && levels < kMaxLevels;
	     next = level(tribe, next->enhancement()), ++levels) {
		std::string added;
		if (const auto* next_site = dynamic_cast<const Widelands::ProductionSiteDescr*>(next)) {
			for (Widelands::DescriptionIndex ware : next_site->output_ware_types()) {
				if (known_wares.insert(ware).second) {
					added += tooltip_icon(tribe.get_ware_descr(ware)->icon_filename());
				}
			}
			for (Widelands::DescriptionIndex worker : next_site->output_worker_types()) {
				if (known_workers.insert(worker).second) {
					added += tooltip_icon(tribe.get_worker_descr(worker)->icon_filename());
				}
			}
		}
		result += "<br>" +
		          heading.as_font_tag(format(_("Enhance to %s"), richtext_escape(next->descname())));
		if (!added.empty()) {
			result += "<space gap=6>" + added;
		}
	}

	if (result.empty()) {
		return result;
	}
	return heading.as_font_tag(_("Production")) + result;
}
