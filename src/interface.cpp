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

#include <obs.hpp>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <vector>
#include <QAbstractItemView>
#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMouseEvent>
#include <QMenu>
#include <QMenuBar>
#include <QObject>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTextDocument>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWidget>
#include "audio.h" // get_audio_event_source()
#include "config.h"
#include "interface.h"
#include "speech.h"
#include "text.h"

using namespace std;

// This file contains all code pertaining strictly to the UI, whether that be adding/handling menu items, dealing with hotkeys, calling into qt or anything similar.

// Experimintal QT event handler and related helper functions which try to make various interfaces more accessible, these are hacks that should really be implemented properly into obs.
qt_event_filter* g_qt_filter = nullptr;
void fix_property_controls(QFormLayout* layout);
void fix_property_editable_list_buttons(QVBoxLayout* buttons) {
	// Editable lists create 5 unlabeled buttons. In order they are add, remove, edit, move up, and move down.
	if (!buttons || buttons->count() < 5) return;
	const char* button_names[5] = {"add", "remove", "edit", "move_up", "move_down"};
	for (int i = 0; i < 5; i++) {
		QPushButton* btn = qobject_cast<QPushButton*>(buttons->itemAt(i)->widget());
		if (btn) btn->setAccessibleName(obs_module_text(button_names[i]));
	}
}
void fix_property_control(QWidget* control, QLayout* layout, QWidget* label_widget = nullptr) {
	QLabel* label = label_widget? qobject_cast<QLabel*>(label_widget) : nullptr;
	if (label_widget && !label) {
		// Usually this means that a label was provided, but a tooltip was provided as well. When this happens the label widget turns into a layout with the actual text we're interested in provided in the first sub widget in this layout.
		QHBoxLayout* lbl_layout = qobject_cast<QHBoxLayout*>(label_widget->layout());
		if (lbl_layout) label = qobject_cast<QLabel*>(lbl_layout->itemAt(0)->widget());
	}
	if (control) {
		QString name = control->accessibleName();
		QGroupBox* group = qobject_cast<QGroupBox*>(control);
		if (group) {
			if (name == "group" && group->title() != "") control->setAccessibleName(group->title());
			QFormLayout* group_layout = qobject_cast<QFormLayout*>(group->layout());
			if (group_layout) fix_property_controls(group_layout);
		}
		else if (name == "" && label) control->setAccessibleName(label->text());
		control->setAccessibleDescription(control->toolTip());
	} else if (layout && layout->count() > 0) {
		QLineEdit* sub_edit = qobject_cast<QLineEdit*>(layout->itemAt(0)->widget());
		QSlider* slider = qobject_cast<QSlider*>(layout->itemAt(0)->widget());
		QSpinBox* spin = qobject_cast<QSpinBox*>(layout->itemAt(layout->count() > 1? 1 : 0)->widget());
		QDoubleSpinBox* dspin = qobject_cast<QDoubleSpinBox*>(layout->itemAt(layout->count() > 1? 1 : 0)->widget());
		QListWidget* list = qobject_cast<QListWidget*>(layout->itemAt(0)->widget());
		if (sub_edit) sub_edit->setAccessibleName(label && label->text() != ""? label->text() : sub_edit->toolTip());
		else if (slider) slider->setAccessibleName(label && label->text() != ""? label->text() : slider->toolTip());
		if (spin) spin->setAccessibleName(label && label->text() != ""? label->text() : spin->toolTip());
		else if (dspin) dspin->setAccessibleName(label && label->text() != ""? label->text() : dspin->toolTip());
		if (list) {
			list->setAccessibleName(label && label->text() != ""? label->text() : list->toolTip());
			if (layout->count() > 1) fix_property_editable_list_buttons(qobject_cast<QVBoxLayout*>(layout->itemAt(1)->layout()));
		}
	}
}
void fix_property_controls(QFormLayout* layout) {
	// Labels all dynamic properties of a dialog created from an obs_properties_t object. Result is undefined if a QFormLayout that is not created by OBSPropertiesView is used.
	for (int i = 0; i < layout->count(); i++) {
		QWidget* w = layout->itemAt(i)->widget();
		QLayout* l = layout->itemAt(i)->layout();
		QWidget* lbl_widget = w? layout->labelForField(w) : layout->labelForField(l);
		fix_property_control(w, l, lbl_widget);
	}
}
QList<QWidget*> property_focus_candidates(QWidget* container, const char* class_name) {
	QList<QWidget*> out;
	for (QWidget* w : container->findChildren<QWidget*>()) {
		if ((w->focusPolicy() & Qt::TabFocus) && strcmp(w->metaObject()->className(), class_name) == 0) out.push_back(w);
	}
	return out;
}
QString property_focus_identity(QWidget* w) {
	QAbstractButton* button = qobject_cast<QAbstractButton*>(w);
	return button && !button->text().isEmpty()? button->text() : w->accessibleName();
}
void fix_properties_view(QWidget* container) {
	// OBSPropertiesView builds a new PropertiesContainer and places it in its scroll area every time a button press or modification requires the properties to be refreshed. The previous container is only scheduled for deletion at that point, so if it held the keyboard focus (for example the button that was just pressed), focus disappears as soon as it is deleted and the user must leave and reenter the window to get it back. OBS restores focus itself only after a modified value, never after a button press.
	QFormLayout* layout = qobject_cast<QFormLayout*>(container->layout());
	if (layout) fix_property_controls(layout);
	QScrollArea* view = nullptr;
	for (QWidget* w = container->parentWidget(); w && !view; w = w->parentWidget()) view = qobject_cast<QScrollArea*>(w);
	QWidget* focus = QApplication::focusWidget();
	if (!view || !focus || !view->isAncestorOf(focus) || container->isAncestorOf(focus)) return;
	QWidget* old_container = focus;
	while (old_container && old_container->objectName() != "PropertiesContainer") old_container = old_container->parentWidget();
	if (!old_container) return;
	QByteArray class_name = focus->metaObject()->className();
	QString identity = property_focus_identity(focus);
	qsizetype index = property_focus_candidates(old_container, class_name.constData()).indexOf(focus);
	QPointer<QScrollArea> view_ptr = view;
	QMetaObject::invokeMethod(container, [=]() {
		QWidget* now = QApplication::focusWidget();
		if (!view_ptr || (now && !(view_ptr->isAncestorOf(now) && !container->isAncestorOf(now)))) return; // Either OBS restored focus itself or the user has already moved elsewhere.
		QList<QWidget*> candidates = property_focus_candidates(container, class_name.constData());
		QWidget* target = nullptr;
		for (QWidget* w : candidates) {
			if (!identity.isEmpty() && w->isEnabled() && w->isVisibleTo(container) && property_focus_identity(w) == identity) {
				target = w;
				break;
			}
		}
		if (!target && index >= 0 && index < candidates.size() && candidates[index]->isEnabled() && candidates[index]->isVisibleTo(container)) target = candidates[index];
		if (!target) {
			for (QPushButton* button : view_ptr->window()->findChildren<QPushButton*>()) {
				if (button->isDefault() && button->isVisible()) {
					target = button;
					break;
				}
			}
		}
		if (target) target->setFocus(Qt::OtherFocusReason);
	}, Qt::QueuedConnection);
}
// Field labels. OBS sets most labels as buddies of their fields, but Qt's accessibility only looks for a buddy label among the field's siblings, and OBS often wraps fields in a frame together with a button, hiding the label. Qt also passes rich text labels through as raw HTML, and some labels in form layouts have no buddy at all. So every field is named from its label when the label is first shown and again whenever the field gains focus, since OBS changes some labels at runtime, such as the stream key label per streaming service.
const char* const LABEL_NAME_PROPERTY = "obs_accessibility_label_name"; // The name and description we gave a field from its label, so that we keep them current but never replace ones OBS set.
const char* const LABEL_DESCRIPTION_PROPERTY = "obs_accessibility_label_description";
const char* const CAPTIONED_PROPERTY = "obs_accessibility_captioned"; // Set on controls named after the caption of their group, see caption_group.
bool is_labelable(QWidget* widget) { return (widget->focusPolicy() & Qt::TabFocus) && !qobject_cast<QAbstractButton*>(widget) && !qobject_cast<QLabel*>(widget); }
void collect_focusable(QWidget* widget, QWidget* root, vector<QWidget*>& out) {
	// In layout order, descending into frames and nested layouts, since the field of a form row may hold the actual input along with buttons. Widgets hidden relative to root are skipped, such as the pages a stacked widget isn't showing or fields OBS hides for the current streaming service.
	if (widget->isWindow() || !widget->isVisibleTo(root)) return;
	if (widget->focusPolicy() & Qt::TabFocus) {
		out.push_back(widget);
		return;
	}
	for (QObject* child : widget->children()) if (child->isWidgetType()) collect_focusable(static_cast<QWidget*>(child), root, out);
}
void collect_focusable(QLayoutItem* item, QWidget* root, vector<QWidget*>& out) {
	if (QWidget* widget = item->widget()) collect_focusable(widget, root, out);
	else if (QLayout* layout = item->layout()) for (int i = 0; i < layout->count(); i++) collect_focusable(layout->itemAt(i), root, out);
}
QList<QFormLayout*> get_form_layouts(QWidget* widget) {
	QLayout* top = widget->layout();
	if (!top) return {};
	QList<QFormLayout*> forms = top->findChildren<QFormLayout*>();
	if (QFormLayout* form = qobject_cast<QFormLayout*>(top)) forms.prepend(form);
	return forms;
}
QString strip_mnemonic(QString text) { return text.replace("&&", QChar(1)).remove('&').replace(QChar(1), "&"); }
bool label_truncated(QLabel* label) { return label->text().endsWith("...") && label->toolTip().startsWith(label->text().chopped(3)); } // OBS's TruncateLabel moves the full text to the tooltip.
QString label_text(QLabel* label) {
	if (label_truncated(label)) return label->toolTip();
	QString text = label->text();
	if (label->textFormat() == Qt::RichText || (label->textFormat() == Qt::AutoText && Qt::mightBeRichText(text))) {
		QTextDocument document;
		document.setHtml(text);
		text = document.toPlainText();
	}
	text.remove(QChar::ObjectReplacementCharacter); // Images, such as the help icon OBS puts after labels that have a tooltip.
	return strip_mnemonic(text).simplified();
}
QLabel* find_buddy_label(QWidget* field) {
	for (QLabel* label : field->window()->findChildren<QLabel*>()) if (label->buddy() == field) return label;
	return nullptr;
}
void set_label_property(QWidget* field, const char* property, const QString& text, void (QWidget::*set)(const QString&), const QString& current) {
	if (!current.isEmpty() && current != field->property(property).toString()) return;
	if (text != current) (field->*set)(text);
	field->setProperty(property, text);
}
void name_field_from_label(QWidget* field, QLabel* label) {
	set_label_property(field, LABEL_NAME_PROPERTY, label_text(label), &QWidget::setAccessibleName, field->accessibleName());
	if (field->toolTip().isEmpty() && !label_truncated(label)) set_label_property(field, LABEL_DESCRIPTION_PROPERTY, label->toolTip(), &QWidget::setAccessibleDescription, field->accessibleDescription());
}
void caption_group(QLabel* caption, const vector<QWidget*>& controls) {
	// A form label whose field holds several inputs, such as a source name before its push to mute and push to talk settings in the audio settings, describes the whole group rather than one field, so each control is named after the caption followed by its own label.
	QString prefix = label_text(caption);
	for (QWidget* control : controls) {
		QString own;
		if (QAbstractButton* button = qobject_cast<QAbstractButton*>(control)) own = strip_mnemonic(button->text());
		else if (QLabel* label = find_buddy_label(control)) own = label_text(label);
		if (own.isEmpty()) continue;
		control->setProperty(CAPTIONED_PROPERTY, true);
		set_label_property(control, LABEL_NAME_PROPERTY, prefix + ", " + own, &QWidget::setAccessibleName, control->accessibleName());
	}
}
void attach_label(QLabel* label) {
	if (label->inherits("OBSHotkeyLabel")) return; // OBS truncates these, and fix_polished_widget names hotkey fields after the full name instead.
	if (!label->buddy() && label->parentWidget()) {
		for (QFormLayout* form : get_form_layouts(label->parentWidget())) {
			int row;
			QFormLayout::ItemRole role;
			form->getWidgetPosition(label, &row, &role);
			if (row < 0) continue;
			QLayoutItem* field = role == QFormLayout::LabelRole? form->itemAt(row, QFormLayout::FieldRole) : nullptr;
			if (!field) break;
			vector<QWidget*> controls;
			collect_focusable(field, label->parentWidget(), controls);
			vector<QWidget*> inputs;
			for (QWidget* control : controls) if (is_labelable(control)) inputs.push_back(control);
			if (inputs.size() > 1) caption_group(label, controls);
			else if (inputs.size() == 1 && !find_buddy_label(inputs[0])) label->setBuddy(inputs[0]);
			break;
		}
	}
	if (label->buddy() && !label->buddy()->property(CAPTIONED_PROPERTY).toBool()) name_field_from_label(label->buddy(), label);
}
QLabel* find_form_label(QWidget* field) {
	// For fields no label names as its buddy, such as the pages of the stacked widget holding the streaming server, whose form row label can only have one of them as its buddy. Walks up to the form row the field is in and accepts its label if the field is the only input showing in that row.
	for (QWidget* row_widget = field; !row_widget->isWindow() && row_widget->parentWidget(); row_widget = row_widget->parentWidget()) {
		QWidget* parent = row_widget->parentWidget();
		for (QFormLayout* form : get_form_layouts(parent)) {
			int row;
			QFormLayout::ItemRole role;
			form->getWidgetPosition(row_widget, &row, &role);
			if (row < 0) continue;
			QLayoutItem* item = role == QFormLayout::FieldRole? form->itemAt(row, QFormLayout::LabelRole) : nullptr;
			QLabel* label = item? qobject_cast<QLabel*>(item->widget()) : nullptr;
			if (!label || label->inherits("OBSHotkeyLabel") || (label->buddy() && label->buddy() != row_widget && !row_widget->isAncestorOf(label->buddy()))) return nullptr;
			vector<QWidget*> controls;
			collect_focusable(row_widget, parent, controls);
			int inputs = 0;
			for (QWidget* control : controls) inputs += is_labelable(control);
			return inputs == 1 && find(controls.begin(), controls.end(), field) != controls.end()? label : nullptr;
		}
	}
	return nullptr;
}
void label_focused_field(QWidget* field) {
	if (!is_labelable(field) || field->property(CAPTIONED_PROPERTY).toBool() || (!field->accessibleName().isEmpty() && field->accessibleName() != field->property(LABEL_NAME_PROPERTY).toString())) return;
	QLabel* label = find_buddy_label(field);
	if (!label) label = find_form_label(field);
	if (label) name_field_from_label(field, label);
}
// OBS's audio mixer dock reorders its focus chain whenever it re-sorts its volume controls, and leaves the last source's controls in a loop with the mixer's scroll area, trapping tab. So inside the mixer, tab moves through its controls in layout order, and leaves the mixer for whatever precedes or follows it in the focus chain.
bool is_tab_stop(QWidget* widget) { return (widget->focusPolicy() & Qt::TabFocus) && !widget->focusProxy() && widget->isVisible() && widget->isEnabled(); }
void collect_tab_order(QLayout* layout, vector<QWidget*>& out);
void collect_tab_order(QWidget* widget, vector<QWidget*>& out) {
	if (!widget->isVisible() || !widget->isEnabled()) return;
	if (is_tab_stop(widget)) out.push_back(widget);
	if (QScrollArea* scroll = qobject_cast<QScrollArea*>(widget)) {
		if (scroll->widget()) collect_tab_order(scroll->widget(), out); // The scroll area itself stays a stop, since its context menu manages the mixer.
	} else if (!(widget->focusPolicy() & Qt::TabFocus) && widget->layout()) collect_tab_order(widget->layout(), out);
}
void collect_tab_order(QLayout* layout, vector<QWidget*>& out) {
	for (int i = 0; i < layout->count(); i++) {
		QLayoutItem* item = layout->itemAt(i);
		if (item->widget()) collect_tab_order(item->widget(), out);
		else if (item->layout()) collect_tab_order(item->layout(), out);
	}
}
QWidget* walk_tab_order(QWidget* start, bool forward, QWidget* skip = nullptr) {
	// The next tab stop along the focus chain, outside skip if given, or nullptr if the chain loops back to start first.
	qsizetype limit = start->window()->findChildren<QWidget*>().size() + 1;
	QWidget* widget = start;
	for (qsizetype i = 0; i < limit; i++) {
		widget = forward? widget->nextInFocusChain() : widget->previousInFocusChain();
		if (widget == start) return nullptr;
		if ((!skip || (widget != skip && !skip->isAncestorOf(widget))) && is_tab_stop(widget)) return widget;
	}
	return nullptr;
}
QWidget* find_mixer(QWidget* widget) {
	while (widget && !widget->inherits("AudioMixer")) widget = widget->parentWidget();
	return widget;
}
bool handle_mixer_tab(QWidget* focus, QKeyEvent* event) {
	bool forward = event->key() == Qt::Key_Tab && !(event->modifiers() & Qt::ShiftModifier);
	QWidget* mixer = find_mixer(focus);
	if (!mixer) {
		// Tabbing into the mixer would land wherever its broken focus chain leads, so enter it at its first or last control instead.
		QWidget* next = walk_tab_order(focus, forward);
		mixer = next? find_mixer(next) : nullptr;
	}
	if (!mixer || !mixer->layout()) return false;
	vector<QWidget*> order;
	collect_tab_order(mixer->layout(), order);
	auto current = find(order.begin(), order.end(), focus);
	QWidget* target = nullptr;
	if (current == order.end()) target = order.empty()? nullptr : forward? order.front() : order.back();
	else if (forward && current + 1 != order.end()) target = *(current + 1);
	else if (!forward && current != order.begin()) target = *(current - 1);
	for (QWidget* start = mixer; !target && start && !start->isWindow(); start = start->parentWidget()) target = walk_tab_order(start, forward, mixer); // Leaving the mixer, walking from an ancestor if the mixer sits in a loop.
	if (!target) return false;
	target->setFocus(forward? Qt::TabFocusReason : Qt::BacktabFocusReason);
	return true;
}
// When a line edit loses focus it deselects its text, and Qt reports that to screen readers while focus is still on the edit, so they announce "unselected" or the deselected text before the newly focused control. Deselect first with the internal line control's signals blocked, which only silences the accessibility event, and then repaint and emit selectionChanged as Qt would have. Spin boxes and editable combo boxes pass their focus loss straight to their inner line edit, so they are handled here too.
void deselect_silently(QObject* watched, QFocusEvent* event) {
	if (event->reason() == Qt::ActiveWindowFocusReason || event->reason() == Qt::PopupFocusReason) return;
	QLineEdit* edit = qobject_cast<QLineEdit*>(watched);
	if (!edit && (qobject_cast<QAbstractSpinBox*>(watched) || qobject_cast<QComboBox*>(watched))) edit = watched->findChild<QLineEdit*>(QString(), Qt::FindDirectChildrenOnly);
	if (!edit || !edit->hasSelectedText()) return;
	QObject* control = nullptr;
	for (QObject* child : edit->children()) if (child->inherits("QWidgetLineControl")) control = child;
	if (!control) return;
	bool blocked = control->blockSignals(true);
	edit->deselect();
	control->blockSignals(blocked);
	edit->update();
	emit edit->selectionChanged();
}
void fix_polished_widget(QWidget* widget) {
	// Polish is sent once to every widget right before it is first shown, which makes it a cheap and reliable point to label widgets that OBS creates without accessible names.
	if (QLabel* label = qobject_cast<QLabel*>(widget)) {
		attach_label(label);
		return;
	}
	const QString& name = widget->objectName();
	if (name == "asyncFilters" || name == "effectFilters") {
		QLabel* label = widget->window()->findChild<QLabel*>(name == "asyncFilters"? "asyncLabel" : "label_2");
		if (label) widget->setAccessibleName(label->text());
		return;
	}
	if (name == "hotkeyFilterSearch" || name == "hotkeyFilterInput") {
		// The hotkey filter labels are not set as buddies of their fields, and they sit in a box layout rather than a form, so attach_label can't pair them.
		QLabel* label = widget->window()->findChild<QLabel*>(name == "hotkeyFilterSearch"? "hotkeySearchLabel" : "hotkeyFilterLabel");
		if (!label) return;
		label->setBuddy(widget);
		name_field_from_label(widget, label);
		return;
	}
	QWidget* parent = widget->parentWidget();
	if (!parent || !parent->inherits("OBSHotkeyWidget")) return;
	// Each binding in the hotkey settings is an edit field followed by revert, clear, add and remove buttons that only show icons and have nothing but a tooltip to describe them.
	if (widget->inherits("OBSHotkeyEdit")) {
		if (widget->accessibleName().isEmpty()) widget->setAccessibleName(parent->accessibleName());
	} else if (QAbstractButton* button = qobject_cast<QAbstractButton*>(widget)) {
		if (button->text().isEmpty() && button->accessibleName().isEmpty()) button->setAccessibleName(button->toolTip());
	}
}

// Item views with controls embedded in their rows, see item_view_controls in interface.h.
const char* const HIDDEN_CONTROL_PROPERTY = "obs_accessibility_hidden"; // Set on controls we hid, so that we never show a control that something else hid.
const char* const SYNCED_TOGGLE_PROPERTY = "obs_accessibility_synced"; // Set on filter enable checkboxes whose state we mirror onto their list item.
vector<item_view_controls*> g_item_view_controls;
void collect_item_controls(QLayout* layout, vector<QAbstractButton*>& out);
void collect_item_controls(QWidget* widget, vector<QAbstractButton*>& out) {
	if (QAbstractButton* button = qobject_cast<QAbstractButton*>(widget)) {
		if (button->focusPolicy() & Qt::TabFocus) out.push_back(button);
	} else if (widget->layout()) collect_item_controls(widget->layout(), out);
}
void collect_item_controls(QLayout* layout, vector<QAbstractButton*>& out) {
	// Walks the layout rather than the child list so that controls come out in visual order, OBS inserts the group expand checkbox at the start of a source item after creating its other checkboxes.
	for (int i = 0; i < layout->count(); i++) {
		QLayoutItem* item = layout->itemAt(i);
		if (item->widget()) collect_item_controls(item->widget(), out);
		else if (item->layout()) collect_item_controls(item->layout(), out);
	}
}
QCheckBox* get_filter_toggle(QListWidget* list, QListWidgetItem* item) {
	QWidget* item_widget = list->itemWidget(item);
	if (!item_widget || !item_widget->layout()) return nullptr;
	vector<QAbstractButton*> controls;
	collect_item_controls(item_widget->layout(), controls);
	return controls.size() == 1? qobject_cast<QCheckBox*>(controls[0]) : nullptr;
}
bool update_filter_item(QObject* context, QListWidget* list, QListWidgetItem* item, const vector<QAbstractButton*>& controls, bool checkable) {
	// Labels a filter list item and its enable checkbox, and when checkable is set, turns the item itself into a checkbox mirroring the filter's enabled state. Returns true if the item now stands in for the enable checkbox.
	QCheckBox* toggle = controls.size() == 1? qobject_cast<QCheckBox*>(controls[0]) : nullptr;
	if (!item || !toggle) return false;
	QLabel* label = list->itemWidget(item)->findChild<QLabel*>();
	if (label) {
		toggle->setAccessibleName(label->text());
		item->setData(Qt::AccessibleTextRole, label->text());
	}
	if (!checkable) {
		if (item->flags() & Qt::ItemIsUserCheckable) {
			item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
			item->setData(Qt::CheckStateRole, QVariant());
		}
		return false;
	}
	if (!toggle->property(SYNCED_TOGGLE_PROPERTY).toBool()) {
		toggle->setProperty(SYNCED_TOGGLE_PROPERTY, true);
		QSizePolicy policy = toggle->sizePolicy();
		policy.setRetainSizeWhenHidden(true); // The list draws the item's own check indicator where the hidden checkbox sat, this keeps the filter name from sliding over it.
		toggle->setSizePolicy(policy);
		QObject::connect(toggle, &QCheckBox::toggled, context, [list, toggle](bool checked) {
			for (int i = 0; i < list->count(); i++) {
				QListWidgetItem* it = list->item(i);
				QWidget* item_widget = list->itemWidget(it);
				if (!item_widget || !item_widget->isAncestorOf(toggle)) continue;
				if (it->flags() & Qt::ItemIsUserCheckable) it->setCheckState(checked? Qt::Checked : Qt::Unchecked);
				return;
			}
		});
	}
	// The check state must be in place before the item becomes checkable, otherwise the itemChanged handler would see an unchecked item next to a checked filter and disable it.
	Qt::CheckState state = toggle->isChecked()? Qt::Checked : Qt::Unchecked;
	if (!item->data(Qt::CheckStateRole).isValid() || item->checkState() != state) item->setCheckState(state);
	if (!(item->flags() & Qt::ItemIsUserCheckable)) item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
	return true;
}
item_view_controls::item_view_controls(QAbstractItemView* view) : QObject(view), view(view), refresh_pending(false), filter_list(false) {
	g_item_view_controls.push_back(this);
	QListWidget* list = qobject_cast<QListWidget*>(view);
	const QString& name = view->objectName();
	filter_list = list && (name == "asyncFilters" || name == "effectFilters") && view->window()->objectName() == "OBSBasicFilters";
	if (!filter_list) return;
	view->installEventFilter(this);
	view->viewport()->installEventFilter(this);
	connect(list, &QListWidget::itemChanged, this, [list](QListWidgetItem* item) {
		// Pressing space on a checkable filter item toggles its check state, forward that to the original checkbox so that OBS enables or disables the filter exactly as if the checkbox had been clicked.
		if (!(item->flags() & Qt::ItemIsUserCheckable) || !item->data(Qt::CheckStateRole).isValid()) return;
		QCheckBox* toggle = get_filter_toggle(list, item);
		if (toggle && toggle->isChecked() != (item->checkState() == Qt::Checked)) toggle->click();
	});
}
bool item_view_controls::eventFilter(QObject* watched, QEvent* event) {
	// Index widgets register as persistent editors, and QAbstractItemView never passes key presses or clicks on a row with a persistent editor to its delegate, which is what would normally toggle a checkable item. So space did nothing but a keyboard search. Toggle the item here exactly as the delegate would have, on space or select and on clicks where the hidden enable checkbox sits.
	QListWidget* list = static_cast<QListWidget*>(view);
	QListWidgetItem* item = nullptr;
	if (event->type() == QEvent::KeyPress && watched == view) {
		QKeyEvent* key = static_cast<QKeyEvent*>(event);
		if ((key->key() == Qt::Key_Space || key->key() == Qt::Key_Select) && !(key->modifiers() & ~Qt::KeypadModifier)) item = list->currentItem();
	} else if (event->type() == QEvent::MouseButtonRelease && watched == view->viewport() && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
		QPoint pos = static_cast<QMouseEvent*>(event)->position().toPoint();
		item = list->itemAt(pos);
		QCheckBox* toggle = item? get_filter_toggle(list, item) : nullptr;
		if (!toggle || toggle->isVisible() || !QRect(toggle->mapTo(view->viewport(), QPoint(0, 0)), toggle->size()).contains(pos)) item = nullptr;
	}
	if (!item || !(item->flags() & Qt::ItemIsUserCheckable)) return false;
	item->setCheckState(item->checkState() == Qt::Checked? Qt::Unchecked : Qt::Checked);
	return event->type() == QEvent::KeyPress;
}
item_view_controls::~item_view_controls() {
	auto it = find(g_item_view_controls.begin(), g_item_view_controls.end(), this);
	if (it != g_item_view_controls.end()) g_item_view_controls.erase(it);
}
void item_view_controls::schedule_refresh() {
	// Index widgets are often added one row at a time while a view is being populated, so coalesce them into a single refresh once control returns to the event loop.
	if (refresh_pending) return;
	refresh_pending = true;
	QMetaObject::invokeMethod(this, &item_view_controls::refresh, Qt::QueuedConnection);
}
void item_view_controls::refresh() {
	refresh_pending = false;
	if (view->selectionModel() != selection_model) {
		if (selection_model) disconnect(selection_model, nullptr, this, nullptr);
		selection_model = view->selectionModel();
		if (selection_model) {
			connect(selection_model, &QItemSelectionModel::currentChanged, this, &item_view_controls::refresh);
			connect(selection_model, &QItemSelectionModel::selectionChanged, this, &item_view_controls::schedule_refresh);
		}
	}
	QAbstractItemModel* model = view->model();
	if (!model) return;
	bool simplify = get_property_bool("simplify_lists");
	QListWidget* list = filter_list? static_cast<QListWidget*>(view) : nullptr;
	QModelIndex root = view->rootIndex(), current = view->currentIndex();
	QWidget* tab_previous = view;
	int rows = model->rowCount(root), columns = model->columnCount(root);
	for (int row = 0; row < rows; row++) {
		bool is_current = current.isValid() && current.row() == row && current.parent() == root && selection_model && selection_model->isRowSelected(row, root); // A row that only has keyboard focus, such as the first source when OBS starts with nothing selected, keeps its controls hidden.
		for (int column = 0; column < columns; column++) {
			QWidget* item_widget = view->indexWidget(model->index(row, column, root));
			if (!item_widget || !item_widget->layout()) continue;
			vector<QAbstractButton*> controls;
			collect_item_controls(item_widget->layout(), controls);
			if (controls.empty()) continue;
			bool checkable_item = list && column == 0 && update_filter_item(this, list, list->item(row), controls, simplify);
			for (QAbstractButton* control : controls) {
				if (control->accessibleName().isEmpty() && control->property("class").toString().split(' ').contains("indicator-expand")) control->setAccessibleName(obs_module_text("group_collapse")); // The checkbox OBS puts before a group's visibility and lock checkboxes, checked while the group is collapsed.
				bool visible = !simplify || (is_current && !checkable_item);
				if (visible && control->property(HIDDEN_CONTROL_PROPERTY).toBool()) {
					control->setProperty(HIDDEN_CONTROL_PROPERTY, false);
					control->show();
				} else if (!visible && control->isVisibleTo(item_widget)) {
					control->setProperty(HIDDEN_CONTROL_PROPERTY, true);
					control->hide();
				}
				if (!simplify || !visible) continue;
				// Index widgets join the end of the window's focus chain when they are created, so without this their controls would be reached only after every other control in the window.
				QWidget::setTabOrder(tab_previous, control);
				tab_previous = control;
			}
		}
	}
}
item_view_controls* item_view_controls::get(QAbstractItemView* view, bool create) {
	for (item_view_controls* c : g_item_view_controls) {
		if (c->view == view) return c;
	}
	return create? new item_view_controls(view) : nullptr;
}
void item_view_controls::refresh_all() {
	for (item_view_controls* c : g_item_view_controls) c->refresh();
}
void item_view_controls::destroy_all() {
	while (!g_item_view_controls.empty()) delete g_item_view_controls.back();
}

// Hotkey settings tree. OBS lays out every hotkey in one long form with an edit field and four buttons per binding, so reaching a hotkey takes a huge number of tab presses. We put a tree of all hotkeys above that form, grouped into core hotkeys, scenes, sources and so on, and only show the form row of the hotkey selected in the tree.
QFormLayout* get_hotkeys_layout(QWidget* page) {
	QFormLayout* outer = page->findChild<QFormLayout*>("hotkeyFormLayout");
	QWidget* container = outer && outer->count()? outer->itemAt(0)->widget() : nullptr;
	return container? qobject_cast<QFormLayout*>(container->layout()) : nullptr;
}
const char* get_hotkey_category(const string& name) {
	// OBS only gives each scene, source, output, encoder or service a name heading in the hotkey form, so look the name up to find which kind of object it is.
	if (OBSSourceAutoRelease source = obs_get_source_by_name(name.c_str())) return obs_source_is_scene(source)? "hotkeys.scenes" : "hotkeys.sources";
	if (OBSOutputAutoRelease output = obs_get_output_by_name(name.c_str())) return "hotkeys.outputs";
	if (OBSEncoderAutoRelease encoder = obs_get_encoder_by_name(name.c_str())) return "hotkeys.encoders";
	if (OBSServiceAutoRelease service = obs_get_service_by_name(name.c_str())) return "hotkeys.services";
	return "hotkeys.other";
}
bool update_hotkey_item(QTreeWidgetItem* item, QFormLayout* layout, const QString& needle, const QString& key, QScrollArea* scroll) {
	// Applies OBS's search filters to a tree item and shows the form row of the current hotkey. Returns whether the item matches, branches match when any hotkey under them does.
	int row = item->data(0, Qt::UserRole).toInt();
	bool match = false;
	if (row < 0) {
		for (int i = 0; i < item->childCount(); i++) match = update_hotkey_item(item->child(i), layout, needle, key, scroll) || match;
	} else {
		QLayoutItem* label = layout->itemAt(row, QFormLayout::LabelRole);
		QLayoutItem* field = layout->itemAt(row, QFormLayout::FieldRole);
		if (!label || !field || !label->widget() || !field->widget()) return false;
		match = needle.isEmpty() || label->widget()->property("fullName").toString().toLower().contains(needle);
		if (match && !key.isEmpty()) {
			QList<QLineEdit*> edits = field->widget()->findChildren<QLineEdit*>();
			match = any_of(edits.begin(), edits.end(), [&key](QLineEdit* edit) { return edit->text() == key; });
		}
		bool current = match && item == item->treeWidget()->currentItem();
		label->widget()->setVisible(current);
		field->widget()->setVisible(current);
		if (current) {
			QWidget* tab_previous = item->treeWidget();
			for (QWidget* control : field->widget()->findChildren<QWidget*>()) {
				if (!(control->focusPolicy() & Qt::TabFocus)) continue;
				QWidget::setTabOrder(tab_previous, control);
				tab_previous = control;
			}
			scroll->ensureWidgetVisible(field->widget());
		}
	}
	if (item->isHidden() == match) item->setHidden(!match); // Every setHidden call relayouts the whole tree, which sends screen readers a model reset that swallows the announcement of the item just moved to.
	return match;
}
void reset_tree_accessibility(QTreeWidget* tree, bool announce_expansion) {
	// Qt's tree accessibility caches one object per visible row, and when rows are collapsed or hidden it re-files the objects of the vanished rows instead of dropping them, leaving stale objects where the rows below now sit. Screen readers then announce nothing for those rows, so clear the cache afterwards. Screen readers query the object behind an event only after receiving it, by which time the reset has replaced the object Qt reported as collapsed or expanded, so the current row is focused again for the fresh object, making screen readers read it along with its new collapsed or expanded state.
	QMetaObject::invokeMethod(tree, [tree, announce_expansion]() {
		QAccessibleTableModelChangeEvent reset(tree, QAccessibleTableModelChangeEvent::ModelReset);
		QAccessible::updateAccessibility(&reset);
		QAccessibleInterface* view = announce_expansion && tree->hasFocus()? QAccessible::queryAccessibleInterface(tree) : nullptr;
		QAccessibleInterface* cell = view? view->focusChild() : nullptr;
		if (!cell) return;
		QAccessibleEvent event(cell, QAccessible::Focus);
		QAccessible::updateAccessibility(&event);
	}, Qt::QueuedConnection);
}
void update_hotkey_tree(QTreeWidget* tree, bool filter_changed) {
	// Always runs queued after OBS's own search, overriding the row visibility it sets.
	QWidget* page = tree->parentWidget();
	QFormLayout* layout = get_hotkeys_layout(page);
	QLineEdit* search = page->findChild<QLineEdit*>("hotkeyFilterSearch");
	QLineEdit* key = page->findChild<QLineEdit*>("hotkeyFilterInput");
	QScrollArea* scroll = page->findChild<QScrollArea*>("hotkeyScrollArea");
	if (!layout || !search || !key || !scroll) return;
	for (int row = 0; row < layout->rowCount(); row++) {
		QLayoutItem* span = layout->itemAt(row, QFormLayout::SpanningRole);
		if (span && span->widget()) span->widget()->hide(); // Name headings, the tree carries them instead.
		else if (span && span->spacerItem()) span->spacerItem()->changeSize(0, 0);
	}
	layout->invalidate();
	QString needle = search->text().toLower();
	for (int i = 0; i < tree->topLevelItemCount(); i++) update_hotkey_item(tree->topLevelItem(i), layout, needle, key->text(), scroll);
	if (!filter_changed) return;
	if (!needle.isEmpty() || !key->text().isEmpty()) tree->expandAll(); // Also a relayout, so only when the filter changes rather than on every move.
	if (!tree->currentItem() || tree->currentItem()->isHidden()) {
		// A hidden current item leaves the tree with nothing to report when it receives focus, so move to the first matching hotkey, or failing that the first visible branch.
		QTreeWidgetItem* first = nullptr;
		for (QTreeWidgetItemIterator i(tree, QTreeWidgetItemIterator::NotHidden); *i; ++i) {
			if (!first) first = *i;
			if ((*i)->data(0, Qt::UserRole).toInt() < 0) continue;
			first = *i;
			break;
		}
		if (first) tree->setCurrentItem(first);
	}
	reset_tree_accessibility(tree, false);
}
void build_hotkey_tree(QWidget* page) {
	QFormLayout* layout = get_hotkeys_layout(page);
	QScrollArea* scroll = page->findChild<QScrollArea*>("hotkeyScrollArea");
	QBoxLayout* page_layout = scroll? qobject_cast<QBoxLayout*>(scroll->parentWidget()->layout()) : nullptr;
	if (!layout || !page_layout || !get_property_bool("simplify_lists")) return;
	QTreeWidget* tree = page->findChild<QTreeWidget*>("obs_accessibility_hotkeys");
	if (!tree) {
		tree = new QTreeWidget(page);
		tree->setObjectName("obs_accessibility_hotkeys");
		tree->setAccessibleName(obs_module_text("hotkey_list"));
		tree->setHeaderHidden(true);
		page_layout->insertWidget(page_layout->indexOf(scroll), tree, 1);
		if (QWidget* reset = page->findChild<QWidget*>("hotkeyFilterReset")) QWidget::setTabOrder(reset, tree);
		QObject::connect(tree, &QTreeWidget::itemCollapsed, tree, [tree]() { reset_tree_accessibility(tree, true); });
		QObject::connect(tree, &QTreeWidget::itemExpanded, tree, [tree]() { reset_tree_accessibility(tree, true); });
		QObject::connect(tree, &QTreeWidget::currentItemChanged, tree, [tree]() { QMetaObject::invokeMethod(tree, [tree]() { update_hotkey_tree(tree, false); }, Qt::QueuedConnection); });
		for (const char* name : {"hotkeyFilterSearch", "hotkeyFilterInput"}) {
			if (QLineEdit* edit = page->findChild<QLineEdit*>(name)) QObject::connect(edit, &QLineEdit::textChanged, tree, [tree]() { QMetaObject::invokeMethod(tree, [tree]() { update_hotkey_tree(tree, true); }, Qt::QueuedConnection); });
		}
	}
	tree->clear();
	map<string, QTreeWidgetItem*> roots;
	auto add_item = [](QTreeWidgetItem* parent, const QString& text, int row) {
		QTreeWidgetItem* item = new QTreeWidgetItem(parent, {text});
		item->setData(0, Qt::UserRole, row);
		return item;
	};
	auto get_root = [&](const char* category) {
		QTreeWidgetItem*& root = roots[category];
		if (!root) {
			root = new QTreeWidgetItem(tree, {obs_module_text(category)});
			root->setData(0, Qt::UserRole, -1);
		}
		return root;
	};
	QTreeWidgetItem* parent = nullptr; // OBS's own hotkeys come first and have no heading, every later hotkey sits under a heading naming its scene, source, output and so on.
	for (int row = 0; row < layout->rowCount(); row++) {
		QLayoutItem* span = layout->itemAt(row, QFormLayout::SpanningRole);
		if (QLabel* heading = span? qobject_cast<QLabel*>(span->widget()) : nullptr) {
			QString name = heading->toolTip().isEmpty()? heading->text() : heading->toolTip(); // OBS truncates long names and moves the full one to the tooltip.
			parent = add_item(get_root(get_hotkey_category(name.toStdString())), name, -1);
			continue;
		}
		QLayoutItem* label = layout->itemAt(row, QFormLayout::LabelRole);
		if (!label || !label->widget()) continue;
		add_item(parent? parent : get_root("hotkeys.core"), label->widget()->property("fullName").toString(), row);
	}
	tree->setCurrentItem(tree->topLevelItem(0));
	update_hotkey_tree(tree, true);
}

qt_event_filter::qt_event_filter(QObject* parent, bool debug) : QObject(parent), debug(debug), replaying_shift(false), forwarding_menu_key(false) {}
bool qt_event_filter::handle_hotkey_edit_key(QWidget* edit, QEvent* event) {
	// OBSHotkeyEdit records a lone press of shift as a binding, so pressing shift+tab to move backwards out of a hotkey field would replace that field's binding with shift. We hold the shift press back until we know what follows it. Tab means navigation, so the press is simply dropped. Any other key gets combined with shift by OBS regardless, because it reads the modifiers from that key's own event. Releasing shift by itself replays the held press, so binding shift alone still works.
	if (replaying_shift) return false;
	if (event->type() == QEvent::FocusOut) {
		if (held_shift_widget == edit) {
			held_shift_widget = nullptr;
			held_shift_press.reset();
		}
		return false;
	}
	QKeyEvent* key = static_cast<QKeyEvent*>(event);
	if (event->type() == QEvent::KeyPress) {
		if (key->key() == Qt::Key_Shift && !(key->modifiers() & ~Qt::ShiftModifier)) {
			if (!key->isAutoRepeat()) {
				held_shift_widget = edit;
				held_shift_press.reset(static_cast<QKeyEvent*>(key->clone()));
			}
			return true;
		}
		held_shift_widget = nullptr;
		held_shift_press.reset();
		return false;
	}
	if (key->key() == Qt::Key_Shift && !key->isAutoRepeat() && held_shift_widget == edit && held_shift_press) {
		replaying_shift = true;
		QCoreApplication::sendEvent(edit, held_shift_press.get());
		replaying_shift = false;
		held_shift_widget = nullptr;
		held_shift_press.reset();
	}
	return false;
}
bool qt_event_filter::handle_menu_key(QWidget* menu, QKeyEvent* event) {
	// Qt's style lets the arrow keys stop on disabled menu items and menu bar entries, such as paste with nothing to paste or Profile while an output is active, but screen readers say nothing for them, so arrowing seems to go dead. Pass the key on until it lands on an enabled item, which keeps Qt's own wrapping, scrolling and submenu behavior. Left and right in a menu opened from the menu bar move along the menu bar, which then has the keyboard.
	int key = event->key();
	bool vertical = (key == Qt::Key_Up || key == Qt::Key_Down) && qobject_cast<QMenu*>(menu), horizontal = key == Qt::Key_Left || key == Qt::Key_Right;
	QMainWindow* main = horizontal? static_cast<QMainWindow*>(obs_frontend_get_main_window()) : nullptr;
	QMenuBar* bar = main? main->menuBar() : nullptr;
	if (forwarding_menu_key || !(vertical || bar) || (event->modifiers() & ~Qt::KeypadModifier)) return false;
	forwarding_menu_key = true;
	QWidget* target = menu;
	QAction* first_disabled = nullptr;
	while (true) {
		unique_ptr<QEvent> copy(event->clone());
		QApplication::sendEvent(target, copy.get());
		QAction* active = vertical? static_cast<QMenu*>(menu)->activeAction() : bar->activeAction();
		if (!active || active->isEnabled() || active == first_disabled) break;
		if (!first_disabled) first_disabled = active;
		if (!vertical) target = bar; // A menu left by moving along the menu bar has closed.
	}
	forwarding_menu_key = false;
	return true;
}
void focus_shown_menu(QMenu* menu) {
	// Qt reports a popup menu opening to UI Automation with nothing but a sound, and selects no item in a context menu, so screen readers stay silent until an arrow key is pressed. Select the first item the way the down arrow would, so it gets announced. Queued because menus opened from the menu bar by keyboard select their first item only after showing.
	QPointer<QMenu> guard(menu);
	QMetaObject::invokeMethod(menu, [guard]() {
		if (!guard || !guard->isVisible() || guard->activeAction() || QApplication::activePopupWidget() != guard) return;
		for (QWidget* widget : QApplication::topLevelWidgets()) {
			if (widget != guard && widget->isVisible() && qobject_cast<QMenu*>(widget)) return; // A submenu opened by hovering its parent item, which should not take the selection from the mouse.
		}
		QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
		QApplication::sendEvent(guard, &down);
	}, Qt::QueuedConnection);
}
bool qt_event_filter::eventFilter(QObject* watched, QEvent* event) {
	// This filter sees every event in the application, so each case does its cheapest checks first and most events fall straight through the switch.
	QEvent::Type type = event->type();
	if (type == QEvent::Timer) return false;
	if (debug) {
		speak(QDebug::toString(event).toStdString());
		return false;
	}
	switch (type) {
		case QEvent::KeyPress:
		case QEvent::KeyRelease:
		case QEvent::FocusOut:
			if (!watched->isWidgetType()) break;
			if (watched->inherits("OBSHotkeyEdit")) return handle_hotkey_edit_key(static_cast<QWidget*>(watched), event);
			if (type == QEvent::FocusOut) deselect_silently(watched, static_cast<QFocusEvent*>(event));
			if (type == QEvent::KeyPress && (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Tab || static_cast<QKeyEvent*>(event)->key() == Qt::Key_Backtab) && !(static_cast<QKeyEvent*>(event)->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) && watched == QApplication::focusWidget() && handle_mixer_tab(static_cast<QWidget*>(watched), static_cast<QKeyEvent*>(event))) return true;
			if (type == QEvent::KeyPress && (qobject_cast<QMenu*>(watched) || qobject_cast<QMenuBar*>(watched))) {
				return handle_menu_key(static_cast<QWidget*>(watched), static_cast<QKeyEvent*>(event));
			}
			break;
		case QEvent::FocusIn:
			if (watched->isWidgetType()) label_focused_field(static_cast<QWidget*>(watched));
			break;
		case QEvent::Show:
			if (QMenu* menu = qobject_cast<QMenu*>(watched)) focus_shown_menu(menu);
			break;
		case QEvent::ChildAdded: {
			// Item views parent the widgets they embed in their rows to their viewport.
			if (!watched->isWidgetType() || !static_cast<QChildEvent*>(event)->child()->isWidgetType()) break;
			QAbstractItemView* view = qobject_cast<QAbstractItemView*>(watched->parent());
			if (view && view->viewport() == watched) item_view_controls::get(view, true)->schedule_refresh();
			break;
		}
		case QEvent::ParentChange:
			if (!watched->isWidgetType()) break;
			if (watched->objectName() == "PropertiesContainer") fix_properties_view(static_cast<QWidget*>(watched));
			else if (watched->parent() && watched->parent()->objectName() == "hotkeyScrollFrame") {
				// OBS adds a freshly built container holding every hotkey row here each time it (re)loads the hotkey settings, and only fills it afterwards.
				QWidget* page = static_cast<QWidget*>(watched);
				while (page && page->objectName() != "hotkeyPage") page = page->parentWidget();
				if (page) QMetaObject::invokeMethod(page, [page]() { build_hotkey_tree(page); }, Qt::QueuedConnection);
			}
			break;
		case QEvent::Polish:
			if (watched->isWidgetType()) fix_polished_widget(static_cast<QWidget*>(watched));
			break;
		default:
			break;
	}
	return false;
}

void on_global_properties(void* data) {
	event_source_data* src = get_audio_event_source();
	if (!src) return;
	obs_frontend_open_source_properties(src->source);
}
bool on_hk_window_hide(void* data, obs_hotkey_pair_id id, obs_hotkey_t *hotkey, bool pressed) {
	QMainWindow* win = static_cast<QMainWindow*>(obs_frontend_get_main_window());
	if (!pressed || !win || !win->isVisible()) return false;
	if (win->menuBar()->hasFocus()) return false;
	QMetaObject::invokeMethod(win, [win]() { win->showMinimized(); }, Qt::QueuedConnection); // Hotkey callbacks run on the OBS hotkey thread, but widgets may only be touched from the UI thread.
	return true;
}
bool on_hk_window_show(void* data, obs_hotkey_pair_id id, obs_hotkey_t *hotkey, bool pressed) {
	QMainWindow* win = static_cast<QMainWindow*>(obs_frontend_get_main_window());
	if (!pressed || !win || win->isVisible()) return false;
	QMetaObject::invokeMethod(win, [win]() {
		win->raise();
		win->show();
		win->activateWindow();
		win->setWindowState((win->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
	}, Qt::QueuedConnection);
	return true;
}
void on_hotkey_bindings_changed(void* param, calldata_t* data) {
	// Save hotkey binding changes for our global custom keys, is this the best way to do it, maybe make even the global keys use the source system instead?
	obs_hotkey_t* hotkey = static_cast<obs_hotkey_t*>(calldata_ptr(data, "key"));
	if (!hotkey) return;
	string hk_name = obs_hotkey_get_name(hotkey);
	if (hk_name == "window_show" || hk_name == "window_hide") {
		OBSDataAutoRelease hotkeys = get_hotkeys_config();
		if (!hotkeys) return;
		OBSDataArrayAutoRelease binding = obs_hotkey_save(obs_hotkey_get_id(hotkey));
		if (binding) obs_data_set_array(hotkeys, obs_hotkey_get_name(hotkey), binding);
		else obs_data_erase(hotkeys, obs_hotkey_get_name(hotkey));
	}
	QMainWindow* win = static_cast<QMainWindow*>(obs_frontend_get_main_window());
	if (win) QMetaObject::invokeMethod(win, [win]() { win->menuBar()->setNativeMenuBar(true); }, Qt::QueuedConnection);
}
void init_interface() {
	obs_frontend_add_tools_menu_item(obs_module_text("props.show"), on_global_properties, nullptr);
	obs_hotkey_pair_id hk_window_vis = obs_hotkey_pair_register_frontend("window_hide", obs_module_text("hk_window_hide"), "window_show", obs_module_text("hk_window_show"), on_hk_window_hide, on_hk_window_show, nullptr, nullptr);
	OBSDataAutoRelease hotkeys = get_hotkeys_config();
	if (hotkeys) {
		OBSDataArrayAutoRelease b0 = obs_data_get_array(hotkeys, "window_hide"), b1 = obs_data_get_array(hotkeys, "window_show");
		obs_hotkey_pair_load(hk_window_vis, b0, b1);
	}
	signal_handler_t* core_handler = obs_get_signal_handler();
	signal_handler_connect(core_handler, "hotkey_bindings_changed", on_hotkey_bindings_changed, nullptr);
	QCoreApplication* app = QCoreApplication::instance();
	g_qt_filter = new qt_event_filter(app);
	app->installEventFilter(g_qt_filter);
}
void shutdown_interface() {
	signal_handler_t* core_handler = obs_get_signal_handler();
	signal_handler_disconnect(core_handler, "hotkey_bindings_changed", on_hotkey_bindings_changed, nullptr);
	QCoreApplication* app = QCoreApplication::instance();
	app->removeEventFilter(g_qt_filter);
	delete g_qt_filter;
	g_qt_filter = nullptr;
	item_view_controls::destroy_all();
}
void refresh_interface_settings() {
	QCoreApplication* app = QCoreApplication::instance();
	if (!app || !g_qt_filter) return;
	QMetaObject::invokeMethod(app, []() { item_view_controls::refresh_all(); }, Qt::QueuedConnection);
}
