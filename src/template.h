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

#pragma once
#include <string>
#include <callback/calldata.h>

class event_type;

// Renders an event message, an inja template such as "{{ source.name }} shown", against a JSON description of the event's calldata and of OBS's global state. Errors are returned as the rendered text so that whoever wrote the template hears what is wrong with it. May be called from any thread.
std::string render_message(const std::string& text, const event_type* event, const calldata_t* data);
// Converts a message written for the template syntax used before inja, such as "{source.name} {source.muted:muted:unmuted}", to the inja equivalent. Only needed to migrate configurations saved by older versions.
std::string convert_legacy_template(const std::string& text);
