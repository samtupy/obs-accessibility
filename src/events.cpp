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

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <fmt/format.h>
#include <obs.h>
#include <obs.hpp>
#include <obs-frontend-api.h>
#include <obs-source.h>
#include <callback/decl.h>
#include "audio.h"
#include "config.h"
#include "events.h"
#include "speech.h"
#include "template.h"
#include "text.h"

using namespace std;
using namespace fmt;

unordered_map<obs_frontend_event, event_type*> g_frontend_event_types;
unordered_map<string, event_type*> g_event_types;
event_type::event_type(obs_frontend_event event, const std::string& id) : id(id), has_event(true), event(event), coalesce_default(false) {
	g_event_types[id] = this;
	g_frontend_event_types[event] = this;
}
event_type::event_type(const std::string& declaration, bool coalesce) : has_event(false), coalesce_default(coalesce) {
	decl_info info = {};
	if (!parse_decl_string(&info, declaration.c_str())) throw runtime_error(format("invalid signal declaration {}", declaration));
	id = info.name;
	for (size_t i = 0; i < info.params.num; i++) {
		params.push_back({info.params.array[i].name, info.params.array[i].type});
		if (primary_data.empty() && params.back().type == CALL_PARAM_TYPE_PTR) primary_data = params.back().name;
	}
	decl_info_free(&info);
	g_event_types[id] = this;
}
string event_type::get_id() const { return id; }
string event_type::get_name() const { return _t(id + ".name", id); }
string event_type::get_description() const { return _t(id + ".description", ""); }
string event_type::get_default_message() const { return _t(id + ".message", ""); }
string event_type::describe() const {
	string desc = get_description();
	if (!desc.empty()) desc = _t("column_join", "; ") + desc;
	return get_name() + desc;
}
bool event_type::get_muted(obs_source_t* event_source) const { return get_event_bool(id, "muted", false, event_source); }
string event_type::get_message(obs_source_t* event_source) const { return get_event_string(id, "message", get_default_message(), event_source); }
bool event_type::get_coalesce() const { return can_coalesce() && get_event_bool(id, "coalesce", coalesce_default); }
bool event_type::can_coalesce() const { return !has_event && primary_data == "source"; }
bool event_type::is_frontend_event() const { return has_event; }
bool event_type::is_signal() const { return !has_event; }
obs_frontend_event event_type::get_frontend_event() const {
	if (!has_event) throw runtime_error(format("{} is not a frontend event", id));
	return event;
}
string event_type::get_primary_data() const {
	if (has_event) throw runtime_error(format("{} is not a signal", id));
	return primary_data;
}
const vector<event_param>& event_type::get_params() const { return params; }
event_type* get_event_type(obs_frontend_event event) {
	if (!g_frontend_event_types.contains(event)) return nullptr;
	return g_frontend_event_types[event];
}
string get_event_type_id(obs_frontend_event event) {
	event_type* e = get_event_type(event);
	return e? e->get_id() : "";
}
event_type* get_event_type(const string& id) {
	if (!g_event_types.contains(id)) return nullptr;
	return g_event_types[id];
}
void get_event_types(vector<string>& out_events) {
	out_events.reserve(g_event_types.size());
	for (auto i : g_event_types) out_events.push_back(i.first);
}
void register_event_types() {
	new event_type(OBS_FRONTEND_EVENT_STREAMING_STARTING, "streaming_starting");
	new event_type(OBS_FRONTEND_EVENT_STREAMING_STARTED, "streaming_started");
	new event_type(OBS_FRONTEND_EVENT_STREAMING_STOPPING, "streaming_stopping");
	new event_type(OBS_FRONTEND_EVENT_STREAMING_STOPPED, "streaming_stopped");
	new event_type(OBS_FRONTEND_EVENT_RECORDING_STARTING, "recording_starting");
	new event_type(OBS_FRONTEND_EVENT_RECORDING_STARTED, "recording_started");
	new event_type(OBS_FRONTEND_EVENT_RECORDING_STOPPING, "recording_stopping");
	new event_type(OBS_FRONTEND_EVENT_RECORDING_STOPPED, "recording_stopped");
	new event_type(OBS_FRONTEND_EVENT_SCENE_CHANGED, "scene_changed");
	new event_type(OBS_FRONTEND_EVENT_SCENE_LIST_CHANGED, "scene_list_changed");
	new event_type(OBS_FRONTEND_EVENT_TRANSITION_CHANGED, "transition_changed");
	new event_type(OBS_FRONTEND_EVENT_TRANSITION_STOPPED, "transition_stopped");
	new event_type(OBS_FRONTEND_EVENT_TRANSITION_LIST_CHANGED, "transition_list_changed");
	new event_type(OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED, "scene_collection_changed");
	new event_type(OBS_FRONTEND_EVENT_SCENE_COLLECTION_LIST_CHANGED, "scene_collection_list_changed");
	new event_type(OBS_FRONTEND_EVENT_PROFILE_CHANGED, "profile_changed");
	new event_type(OBS_FRONTEND_EVENT_PROFILE_LIST_CHANGED, "profile_list_changed");
	new event_type(OBS_FRONTEND_EVENT_REPLAY_BUFFER_STARTING, "replay_buffer_starting");
	new event_type(OBS_FRONTEND_EVENT_REPLAY_BUFFER_STARTED, "replay_buffer_started");
	new event_type(OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPING, "replay_buffer_stopping");
	new event_type(OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPED, "replay_buffer_stopped");
	new event_type(OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED, "studio_mode_enabled");
	new event_type(OBS_FRONTEND_EVENT_STUDIO_MODE_DISABLED, "studio_mode_disabled");
	new event_type(OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED, "preview_scene_changed");
	new event_type(OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP, "scene_collection_cleanup");
	new event_type(OBS_FRONTEND_EVENT_FINISHED_LOADING, "finished_loading");
	new event_type(OBS_FRONTEND_EVENT_RECORDING_PAUSED, "recording_paused");
	new event_type(OBS_FRONTEND_EVENT_RECORDING_UNPAUSED, "recording_unpaused");
	new event_type(OBS_FRONTEND_EVENT_TRANSITION_DURATION_CHANGED, "transition_duration_changed");
	new event_type(OBS_FRONTEND_EVENT_REPLAY_BUFFER_SAVED, "replay_buffer_saved");
	new event_type(OBS_FRONTEND_EVENT_VIRTUALCAM_STARTED, "virtualcam_started");
	new event_type(OBS_FRONTEND_EVENT_VIRTUALCAM_STOPPED, "virtualcam_stopped");
	new event_type(OBS_FRONTEND_EVENT_TBAR_VALUE_CHANGED, "tbar_value_changed");
	new event_type(OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING, "scene_collection_changing");
	new event_type(OBS_FRONTEND_EVENT_PROFILE_CHANGING, "profile_changing");
	new event_type(OBS_FRONTEND_EVENT_PROFILE_RENAMED, "profile_renamed");
	new event_type(OBS_FRONTEND_EVENT_SCENE_COLLECTION_RENAMED, "scene_collection_renamed");
	new event_type(OBS_FRONTEND_EVENT_THEME_CHANGED, "theme_changed");
	new event_type(OBS_FRONTEND_EVENT_SCREENSHOT_TAKEN, "screenshot_taken");
	new event_type(OBS_FRONTEND_EVENT_CANVAS_ADDED, "canvas_added");
	new event_type(OBS_FRONTEND_EVENT_CANVAS_REMOVED, "canvas_removed");
	new event_type("void source_create(ptr source)");
	new event_type("void source_destroy(ptr source)");
	new event_type("void source_remove(ptr source)");
	new event_type("void source_update(ptr source)");
	new event_type("void source_save(ptr source)");
	new event_type("void source_load(ptr source)");
	new event_type("void source_activate(ptr source)", true);
	new event_type("void source_deactivate(ptr source)", true);
	new event_type("void source_show(ptr source)", true);
	new event_type("void source_hide(ptr source)", true);
	new event_type("void source_rename(ptr source, string new_name, string prev_name)");
	new event_type("void source_volume(ptr source, in out float volume)");
	new event_type("void source_audio_activate(ptr source)");
	new event_type("void source_audio_deactivate(ptr source)");
	new event_type("void source_filter_add(ptr source, ptr filter)");
	new event_type("void source_filter_remove(ptr source, ptr filter)");
	new event_type("void source_transition_start(ptr source)");
	new event_type("void source_transition_video_stop(ptr source)");
	new event_type("void source_transition_stop(ptr source)");
	new event_type("void channel_change(int channel, in out ptr source, ptr prev_source)");
	new event_type("void hotkey_layout_change()");
	new event_type("void hotkey_register(ptr hotkey)");
	new event_type("void hotkey_unregister(ptr hotkey)");
	new event_type("void hotkey_bindings_changed(ptr hotkey)");
	new event_type("void canvas_create(ptr canvas)");
	new event_type("void canvas_remove(ptr canvas)");
	new event_type("void canvas_destroy(ptr canvas)");
	new event_type("void canvas_video_reset(ptr canvas)");
	new event_type("void canvas_rename(ptr canvas, string new_name, string prev_name)");
	new event_type("void video_reset()");
}
void unregister_event_types() {
	for (auto i : g_event_types) delete i.second;
	g_event_types.clear();
	g_frontend_event_types.clear();
}

atomic<bool> g_receive_events = false; // Set to true when program finishes loading, false when we start to exit.
void on_event(obs_frontend_event event, void*) {
	switch (event) {
		case OBS_FRONTEND_EVENT_FINISHED_LOADING:
			g_receive_events = true;
			break;
		case OBS_FRONTEND_EVENT_EXIT:
		case OBS_FRONTEND_EVENT_SCRIPTING_SHUTDOWN:
			g_receive_events = false;
			save_config();
			shutdown_audio();
			break;
		default:
			break;
	}
	if (!g_receive_events) return;
	event_type* event_obj = get_event_type(event);
	if (!event_obj) return;
	play(event_obj->get_id());
	if (!get_property_bool("speech")) return;
	string text = render_message(event_obj->get_message(), event_obj, nullptr);
	if (text.empty()) return;
	speak(text, get_property_bool("speech_interrupt"));
}
// Showing, hiding, activating or deactivating a group or scene makes libobs raise the same signal for every source inside it before the group or scene itself, so hiding a group of 5 sources would otherwise produce 6 sounds and announcements. Libobs gives us no way to tell at the time of a child's signal whether it is part of such a cascade, so events that can cascade wait in a queue until no further event has arrived for a short while, and are then dropped if a later queued event of the same type belongs to a scene or group containing their source.
const auto COALESCE_DELAY = chrono::milliseconds(25);
struct queued_event {
	event_type* type;
	OBSSource source;
	string text; // Rendered when the signal arrives, so that variables reflect that moment.
};
mutex g_queue_mutex;
condition_variable g_queue_cv;
deque<queued_event> g_queue;
chrono::steady_clock::time_point g_queue_deadline;
bool g_queue_stop = false;
thread g_queue_thread;
void report_event(event_type* event, const string& text) {
	play(event->get_id());
	if (!text.empty()) speak(text, get_property_bool("speech_interrupt"));
}
bool source_contains(obs_source_t* parent, obs_source_t* child) {
	obs_scene_t* scene = obs_group_or_scene_from_source(parent);
	return scene && child != parent && obs_scene_find_source_recursive(scene, obs_source_get_name(child));
}
void event_queue_thread() {
	unique_lock<mutex> lock(g_queue_mutex);
	while (!g_queue_stop) {
		if (g_queue.empty()) g_queue_cv.wait(lock);
		else if (chrono::steady_clock::now() < g_queue_deadline) g_queue_cv.wait_until(lock, g_queue_deadline);
		else {
			deque<queued_event> batch;
			batch.swap(g_queue);
			lock.unlock();
			for (size_t i = 0; i < batch.size(); i++) {
				bool superseded = false;
				for (size_t j = i + 1; j < batch.size() && !superseded; j++) superseded = batch[j].type == batch[i].type && batch[i].source && batch[j].source && source_contains(batch[j].source, batch[i].source);
				if (!superseded && g_receive_events) report_event(batch[i].type, batch[i].text);
			}
			lock.lock();
		}
	}
}
void on_signal(void*, const char* signal_name, calldata_t* data) {
	if (!g_receive_events) return;
	event_type* event_obj = get_event_type(signal_name);
	if (!event_obj) return;
	string text = get_property_bool("speech")? render_message(event_obj->get_message(), event_obj, data) : "";
	if (!event_obj->get_coalesce()) {
		report_event(event_obj, text);
		return;
	}
	OBSSource source = data? static_cast<obs_source_t*>(calldata_ptr(data, "source")) : nullptr;
	{
		lock_guard<mutex> lock(g_queue_mutex);
		g_queue.push_back({event_obj, source, text});
		g_queue_deadline = chrono::steady_clock::now() + COALESCE_DELAY;
	}
	g_queue_cv.notify_one();
}
void init_events() {
	register_event_types();
	signal_handler_t* core_handler = obs_get_signal_handler();
	signal_handler_connect_global(core_handler, on_signal, nullptr);
	obs_frontend_add_event_callback(on_event, nullptr);
	g_queue_stop = false;
	g_queue_thread = thread(event_queue_thread);
}
void shutdown_events() {
	signal_handler_t* core_handler = obs_get_signal_handler();
	signal_handler_disconnect_global(core_handler, on_signal, nullptr);
	obs_frontend_remove_event_callback(on_event, nullptr);
	{
		lock_guard<mutex> lock(g_queue_mutex);
		g_queue_stop = true;
		g_queue.clear();
	}
	g_queue_cv.notify_one();
	if (g_queue_thread.joinable()) g_queue_thread.join();
	unregister_event_types();
}
