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
#include <memory>
#include <string>
#include <QtCore/QEvent>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtGui/QKeyEvent>
class QAbstractItemView;
class QItemSelectionModel;
class QListWidget;
class QListWidgetItem;
class QWidget;

class qt_event_filter : public QObject {
	Q_OBJECT
	bool debug;
	QPointer<QWidget> held_shift_widget; // A hotkey edit field whose lone shift key press we are holding back, see handle_hotkey_edit_key.
	std::unique_ptr<QKeyEvent> held_shift_press;
	bool replaying_shift;
	bool forwarding_menu_key; // Set while handle_menu_key passes an arrow key on to a menu, so that the filter lets it through.
	bool handle_hotkey_edit_key(QWidget* edit, QEvent* event);
	bool handle_menu_key(QWidget* menu, QKeyEvent* event); // menu is a QMenu or QMenuBar.
public:
	qt_event_filter(QObject* parent, bool debug = false);
protected:
	bool eventFilter(QObject* watched, QEvent* event) override;
};

// Attached to item views that embed controls in their rows, such as the visibility and lock checkboxes of every item in the sources list. Hides those controls for all rows but the current one and moves the current row's controls directly after the view in the tab order, so that a keyboard user arrows through a clean list and tabs once to reach the controls for the focused item. In the filters dialog the list items are additionally made checkable so that the enable checkbox becomes part of the item itself.
class item_view_controls : public QObject {
	Q_OBJECT
	QAbstractItemView* view;
	QPointer<QItemSelectionModel> selection_model;
	bool refresh_pending;
	bool filter_list;
public:
	item_view_controls(QAbstractItemView* view);
	~item_view_controls();
	void schedule_refresh();
	void refresh();
	static item_view_controls* get(QAbstractItemView* view, bool create = false);
	static void refresh_all();
	static void destroy_all();
protected:
	bool eventFilter(QObject* watched, QEvent* event) override;
};

void init_interface();
void shutdown_interface();
void refresh_interface_settings(); // Call when plugin settings change, may be called from any thread.
