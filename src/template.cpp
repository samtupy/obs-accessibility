/*
 OBS Accessibility
 Copyright (C) 2025 Sam Tupy Productions <webmaster@samtupy.com>

 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License along
 with this program. If not, see <https://www.gnu.org/licenses/>
*/

#include <cmath>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <fmt/format.h>
#include <inja/inja.hpp>
#include <obs.h>
#include <obs.hpp>
#include <obs-frontend-api.h>
#include "events.h"
#include "template.h"
#include "text.h"

using namespace std;
using json = nlohmann::json;

// Messages are rendered against a JSON object built fresh for every event. Describing everything OBS knows each time would be wasteful, so the costly parts, such as the list of every source, a source's settings or a scene's items, are only included when the template text mentions their key. A false positive merely costs a little time.
struct template_scope {
	const string& text;
	bool uses(const char* key) const { return text.find(key) != string::npos; }
};
const int MAX_DEPTH = 4; // Limits how deeply scene items, filters and filter parents nest, since a filter's parent lists its filters, each of which has a parent and so on.
const char* MONITORING_TYPES[] = {"none", "monitor_only", "monitor_and_output"};

inline const char* str(const char* s) { return s? s : ""; }
json describe_source(obs_source_t* source, const template_scope& scope, int depth = 0) {
	if (!source) return nullptr;
	struct child_list {
		const template_scope& scope;
		int depth;
		json list = json::array();
	};
	obs_source_type type = obs_source_get_type(source);
	const char* type_id = obs_source_get_id(source);
	float volume = obs_source_get_volume(source), balance = obs_source_get_balance_value(source);
	obs_monitoring_type monitoring = obs_source_get_monitoring_type(source);
	const char* kind = type == OBS_SOURCE_TYPE_FILTER? "filter" : type == OBS_SOURCE_TYPE_TRANSITION? "transition" : type == OBS_SOURCE_TYPE_SCENE? (obs_source_is_group(source)? "group" : "scene") : "input";
	json result = {{"name", str(obs_source_get_name(source))}, {"uuid", str(obs_source_get_uuid(source))}, {"type_id", str(type_id)}, {"type_name", str(obs_source_get_display_name(type_id))}, {"kind", kind}, {"volume", volume}, {"volume_percent", int(round(volume * 100))}, {"volume_db", volume > 0? round(log10(volume) * 200) / 10 : -100.0}, {"balance", balance}, {"balance_percent", int(round(balance * 100))}, {"muted", obs_source_muted(source)}, {"active", obs_source_active(source)}, {"showing", obs_source_showing(source)}, {"enabled", obs_source_enabled(source)}, {"audio", (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) != 0}, {"monitoring", monitoring >= 0 && monitoring < 3? MONITORING_TYPES[monitoring] : ""}, {"sync_offset", obs_source_get_sync_offset(source) / 1000000}, {"width", obs_source_get_width(source)}, {"height", obs_source_get_height(source)}};
	if (scope.uses("settings")) {
		OBSDataAutoRelease settings = obs_source_get_settings(source);
		result["settings"] = settings? json::parse(str(obs_data_get_json(settings)), nullptr, false) : json::object();
	}
	if (depth >= MAX_DEPTH) return result;
	if (scope.uses("filters")) {
		child_list filters{scope, depth + 1};
		obs_source_enum_filters(source, [](obs_source_t*, obs_source_t* filter, void* param) {
			child_list* filters = (child_list*)param;
			filters->list.push_back(describe_source(filter, filters->scope, filters->depth));
		}, &filters);
		result["filters"] = std::move(filters.list);
	}
	if (type == OBS_SOURCE_TYPE_FILTER && scope.uses("parent")) result["parent"] = describe_source(obs_filter_get_parent(source), scope, depth + 1);
	obs_scene_t* scene = type == OBS_SOURCE_TYPE_SCENE && scope.uses("items")? obs_group_or_scene_from_source(source) : nullptr;
	if (scene) {
		child_list items{scope, depth + 1};
		obs_scene_enum_items(scene, [](obs_scene_t*, obs_sceneitem_t* item, void* param) {
			child_list* items = (child_list*)param;
			json description = describe_source(obs_sceneitem_get_source(item), items->scope, items->depth);
			description["visible"] = obs_sceneitem_visible(item);
			description["locked"] = obs_sceneitem_locked(item);
			items->list.insert(items->list.begin(), std::move(description)); // Libobs enumerates from the bottom up, while the sources list shows the topmost item first.
			return true;
		}, &items);
		result["items"] = std::move(items.list);
	}
	return result;
}
json describe_param(const event_param& param, const calldata_t* data, const template_scope& scope) {
	const char* name = param.name.c_str();
	switch (param.type) {
		case CALL_PARAM_TYPE_INT: return calldata_int(data, name);
		case CALL_PARAM_TYPE_FLOAT: return calldata_float(data, name);
		case CALL_PARAM_TYPE_BOOL: return calldata_bool(data, name);
		case CALL_PARAM_TYPE_STRING: return str(calldata_string(data, name));
		case CALL_PARAM_TYPE_PTR: {
			void* ptr = calldata_ptr(data, name);
			if (!ptr && param.name == "hotkey") ptr = calldata_ptr(data, "key"); // Libobs declares its hotkey signals with a hotkey parameter but passes it as key.
			if (!ptr) return nullptr;
			if (param.name == "hotkey") {
				obs_hotkey_t* hotkey = (obs_hotkey_t*)ptr;
				return {{"name", str(obs_hotkey_get_name(hotkey))}, {"description", str(obs_hotkey_get_description(hotkey))}, {"id", obs_hotkey_get_id(hotkey)}};
			} else if (param.name == "filter" || param.name.find("source") != string::npos) return describe_source((obs_source_t*)ptr, scope);
			return nullptr; // Canvases are left out because describing them requires OBS 31.1, and the plugin should still load in older versions.
		}
		default: return nullptr;
	}
}
json describe_source_list(void (*enumerate)(bool (*)(void*, obs_source_t*), void*), const template_scope& scope, bool scenes) {
	struct source_list {
		const template_scope& scope;
		bool scenes;
		json list = json::array();
	} sources{scope, scenes};
	enumerate([](void* param, obs_source_t* source) {
		source_list* sources = (source_list*)param;
		if (!sources->scenes || !obs_source_is_group(source)) sources->list.push_back(describe_source(source, sources->scope, 1));
		return true;
	}, &sources);
	return std::move(sources.list);
}
// Everything the template can see: the event's own calldata under its parameter names, such as source or new_name, plus OBS's global state. All of it comes from libobs or from frontend functions that only read a value, because signals arrive on whichever thread raised them.
json describe_event(const event_type* event, const calldata_t* data, const template_scope& scope) {
	json context = {{"id", event? event->get_id() : ""}, {"event", {{"id", event? event->get_id() : ""}, {"name", event? event->get_name() : ""}}}, {"streaming", obs_frontend_streaming_active()}, {"recording", obs_frontend_recording_active()}, {"recording_paused", obs_frontend_recording_paused()}, {"replay_buffer", obs_frontend_replay_buffer_active()}, {"virtualcam", obs_frontend_virtualcam_active()}, {"studio_mode", obs_frontend_preview_program_mode_active()}};
	if (scope.uses("scene")) {
		OBSSourceAutoRelease scene = obs_frontend_get_current_scene();
		context["scene"] = describe_source(scene, scope);
	}
	if (scope.uses("preview_scene")) {
		OBSSourceAutoRelease scene = obs_frontend_get_current_preview_scene();
		context["preview_scene"] = describe_source(scene, scope);
	}
	if (scope.uses("transition")) {
		OBSSourceAutoRelease transition = obs_get_output_source(0); // The frontend always places the active transition on output channel 0, and asking libobs avoids reading the frontend's transition list from another thread.
		context["transition"] = describe_source(transition, scope);
	}
	if (scope.uses("scenes")) context["scenes"] = describe_source_list(obs_enum_scenes, scope, true);
	if (scope.uses("sources")) context["sources"] = describe_source_list(obs_enum_sources, scope, false);
	if (scope.uses("tbar")) context["tbar"] = obs_frontend_get_tbar_position();
	if (scope.uses("profile")) {
		char* profile = obs_frontend_get_current_profile();
		context["profile"] = str(profile);
		bfree(profile);
	}
	if (scope.uses("scene_collection")) {
		char* collection = obs_frontend_get_current_scene_collection();
		context["scene_collection"] = str(collection);
		bfree(collection);
	}
	if (event && data) for (const event_param& param : event->get_params()) context[param.name] = describe_param(param, data, scope);
	return context;
}

mutex g_template_mutex; // Guards everything below, since inja environments are not thread safe.
unique_ptr<inja::Environment> g_environment;
unordered_map<string, inja::Template> g_templates; // Parsed templates by their text, so that a message is only parsed once.
const template_scope* g_render_scope = nullptr; // The scope of the message being rendered, for callbacks.
inja::Environment& get_environment() {
	if (g_environment) return *g_environment;
	g_environment = make_unique<inja::Environment>();
	inja::Environment& env = *g_environment;
	env.set_search_included_templates_in_files(false); // Messages have no business reading files.
	env.set_include_callback([](const filesystem::path&, const string& name) -> inja::Template { throw inja::FileError("includes are not supported: " + name); });
	env.add_callback("source", 1, [](inja::Arguments& args) {
		OBSSourceAutoRelease source = obs_get_source_by_name(args[0]->get<string>().c_str());
		return describe_source(source, *g_render_scope);
	});
	return env;
}
string render_message(const string& text, const event_type* event, const calldata_t* data) {
	if (text.empty()) return text;
	template_scope scope{text};
	lock_guard<mutex> lock(g_template_mutex);
	try {
		json context = describe_event(event, data, scope);
		inja::Environment& env = get_environment();
		auto tmpl = g_templates.find(text);
		if (tmpl == g_templates.end()) {
			if (g_templates.size() > 256) g_templates.clear();
			tmpl = g_templates.emplace(text, env.parse(text)).first;
		}
		g_render_scope = &scope;
		return env.render(tmpl->second, context);
	} catch (const exception& e) {
		return fmt::format(fmt::runtime(_t("template_error")), e.what());
	}
}

string convert_legacy_text(const string& text) {
	// Inja only treats {{, {% and {# as delimiters, but a literal brace could still form one with the brace of a following expression, so all of them are written as expressions.
	string result;
	for (char c : text) {
		if (c == '{') result += "{{ \"{\" }}";
		else result += c;
	}
	return result;
}
string convert_legacy_variable(const string& variable) {
	static const pair<string, string> renames[] = {{"volume%", "volume_percent"}, {"balance%", "balance_percent"}, {"typeid", "type_id"}, {"typename", "type_name"}};
	size_t dot = variable.rfind('.');
	if (dot == string::npos) return variable;
	for (const auto& rename : renames) if (variable.substr(dot + 1) == rename.first) return variable.substr(0, dot + 1) + rename.second;
	return variable;
}
string convert_legacy_template(const string& text) {
	string result, literal;
	for (size_t i = 0; i < text.size(); i++) {
		char c = text[i];
		if (c == '\\' && i + 1 < text.size() && (text[i + 1] == '{' || text[i + 1] == '}' || text[i + 1] == '\\')) {
			literal += text[++i];
			continue;
		} else if (c != '{') {
			literal += c;
			continue;
		}
		size_t end = i, level = 0;
		for (; end < text.size(); end++) {
			if (text[end] == '\\') end++;
			else if (text[end] == '{') level++;
			else if (text[end] == '}' && !--level) break;
		}
		if (end >= text.size()) { // Unterminated, which the old engine left as is.
			literal += text.substr(i);
			break;
		}
		vector<string> parts(1); // The variable, then the optional true and false texts of a conditional, separated by unescaped colons.
		for (size_t j = i + 1; j < end; j++) {
			if (text[j] == '\\' && j + 1 < end && string("{}\\:").find(text[j + 1]) != string::npos) parts.back() += text[++j];
			else if (text[j] == ':' && parts.size() < 3) parts.emplace_back();
			else parts.back() += text[j];
		}
		result += convert_legacy_text(literal);
		literal.clear();
		string variable = convert_legacy_variable(parts[0]);
		if (parts.size() == 1) result += "{{ " + variable + " }}";
		else result += "{% if " + variable + " %}" + convert_legacy_text(parts[1]) + "{% else %}" + (parts.size() > 2? convert_legacy_text(parts[2]) : "") + "{% endif %}";
		i = end;
	}
	return result + convert_legacy_text(literal);
}
