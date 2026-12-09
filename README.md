# OBS Accessibility plugin

Binaries available on the  [releases page](https://github.com/samtupy/obs-accessibility/releases)

## Introduction

This is a plugin for [OBS](https://obsproject.com) that adds audio queues, screen reader announcements and other accessibility features to the software.

This plugin is currently only available for windows, I may add support for other platforms later if requested and if possible.

### Features

* Comprehensive audio and speech event feedback system which can notify you about over 70 different events.
* The vast mejority of widgets in all source or filter property dialogs are labeled.
* Filters are named in the source filters list, and each filter is a checkbox that can be enabled or disabled by pressing space.
* Lists with checkboxes on every item, such as the sources list, only show the checkboxes of the focused item, placed directly after the list in the tab order.
* Pressing a button in a source properties dialog no longer requires refocusing the window to regain keyboard navigation.
* The hotkey settings show a tree of every hotkey grouped into core, scene, source and output hotkeys, and only the fields for the hotkey selected in that tree, instead of a field and four buttons for every hotkey at once.
* Shift+tab can be used to move backwards out of hotkey fields in the hotkey settings without binding shift, and the buttons next to each hotkey field are labeled.
* Configurable hotkey pair to hide and unhide the OBS main window.

## building

This project uses CMake and VCPKG. VCPKG is provided via submodule, CMake is expected to be on your path.

Clone the repository:
```git clone --recursive https://github.com/samtupy/obs-accessibility```

Configure CMake:
```cmake --preset windows-x64```

Build:
```cmake --build --preset windows-x64```

Optional - install to OBS program data if on system (make sure OBS is not running):
```cmake --install build_x64 --config RelWithDebInfo```

Optional - install to a custom directory (replace dirname with your path):
```cmake --install build_x64 --config RelWithDebInfo --prefix dirname```

## Event feedback

This plugin can provide sound or text feedback for over 70 different events or signals from the OBS application. These could be anything from recording starting pausing or stopping, to sources being shown/hidden, to many other different notifications OBS gives developers.

Not all events have sounds by default, you can add sounds from their names in the data/earcon folder, or you can customize the path sounds are searched from in the accessibility settings found under the tools menu. We use miniaudio for sound playback, so the supported formats are currently .wav, .flac and .mp3 with plans for .ogg and .opus soon.

While by default the audio produced by this plugin is heard through the configured monitoring device in OBS, it is also possible to add the accessibility events as a source in your scene, and set a different sound path / mute different sets of events for each source. While not useful to most, it was simple to add and could be useful if one wants certain accessibility events to be heard on their streams.

Similar to the audio, most events do not have a speech message by default. Default event messages are stored in the data/locale folder of the plugin. However, you can set the messages in the accessibility settings interface as well.

Showing, hiding, activating or deactivating a group or scene makes OBS report the same event for every source inside it before the group or scene itself. To avoid a burst of sounds and announcements, these events wait about 25 milliseconds before being reported, and an event is skipped when a group or scene containing its source reports the same event right after it. So hiding a group is announced once, while hiding a single source inside it is still announced. This can be turned on or off per event when editing it in the accessibility settings.

### Dynamic event message content
Many times you may want some piece of information to be spoken during an event notification. For example if you wish to hear a message when a source is muted, you might want to know the name of the source that is muted. For this reason, event messages are templates rendered by [inja](https://github.com/pantor/inja), a template engine similar to Jinja. ```{{ source.name }} muted``` for example.

Values are inserted with ```{{ value }}```, and values inside objects are reached with dots, as in ```{{ source.name }}``` or ```{{ scene.items }}```. Inja also supports conditions, loops, arithmetic and functions, so a message can depend on anything OBS knows at the moment the event happens, not just on the event itself. A few examples:
* ```{{ source.name }} {% if source.muted %}muted{% else %}unmuted{% endif %}```
* ```{{ source.name }} at {{ source.volume_percent }} percent```
* ```{% if recording %}Recording, {% endif %}scene {{ scene.name }}```
* ```{% if source("Mic").muted %}Your microphone is muted!{% endif %}```
* ```{% for item in scene.items %}{% if item.visible %}{{ item.name }}, {% endif %}{% endfor %}```

See the [inja documentation](https://pantor.github.io/inja/) for everything templates can do. If a template has an error, such as a misspelled value, the error is spoken instead of the message.

Every message can use these values:
* id: The ID of the event, also available as event.id along with its display name in event.name.
* streaming, recording, recording_paused, replay_buffer, virtualcam, studio_mode: Whether each of these is currently active.
* scene: The current program scene.
* preview_scene: The current preview scene in studio mode.
* transition: The current transition.
* scenes: A list of every scene.
* sources: A list of every source that isn't a scene, filter or transition.
* tbar: The transition bar position.
* profile, scene_collection: The names of the current profile and scene collection.
* source("name"): A function returning the source, scene or filter with the given name.

Events raised by OBS signals additionally receive the signal's own data, named as OBS names it. Most such events carry a source, events about filters carry the source and its filter, renaming events carry new_name and prev_name, source_volume carries the new volume, and hotkey events carry a hotkey object with a name, description and id.

Sources, scenes, filters and transitions are objects with these values:
* name, uuid: The name and unique ID of the source.
* type_id, type_name: The ID and display name of the source's type, for example all audio monitor filters share a type.
* kind: input, filter, transition, scene or group.
* volume, volume_percent, volume_db: The volume between 0 and 1, between 0 and 100 and in decibels.
* balance, balance_percent: The balance between 0 and 1 and between 0 and 100.
* muted, active, showing, enabled, audio: Whether the source is muted, active in the program output, showing anywhere, enabled and whether it has audio.
* monitoring: none, monitor_only or monitor_and_output.
* sync_offset: The audio sync offset in milliseconds.
* width, height: The size of the source.
* settings: The source's settings, as stored by its type.
* filters: A list of the source's filters.
* parent: For a filter, the source it belongs to.
* items: For a scene or group, a list of its sources from the top down, each also having visible and locked values.

Messages written for the simpler template syntax of earlier versions, such as ```{source.name}```, are converted to the new syntax automatically the first time a newer version of the plugin loads.

## Window visibility hotkey

After this plugin is installed, you can visit the OBS hotkey settings and type "obs window" into the filter box to locate the plugin's hotkey pair to minimize/restore the OBS main window. Particularly when "always minimize to system tray instead of task bar" is checked in the OBS general settings, this is a great way to keep OBS invisible while being able to bring it back and make a tweak exactly when you need. The feature might need a bit of improvement when the window is set to minimize to task bar instead of tray.

## User Interface Tweaks

This plugin automatically hooks into the QT Widgets event stream when it is installed, and attempts to make certain dialogs more accessible. Many times OBS does provide labels for things, but they aren't linked to the associated control in a way that screen readers can see them correctly. QT provides an accessibility API though, so in some cases when we know where labels for certain controls are, we can set the accessible names and/or descriptions for those controls, thus labeling them hopefully without altering the visual interface. At some point I hope to submit some of the interface fixes this plugin performs as pull requests to the OBS program itself.

Filters and Scenes are actually just types of sources, and all sources use a common API to display their properties. Without this plugin, almost all controls save checkboxes and buttons are unlabeled, but once the plugin is installed there will be labels for the vast mejority of control types in all source property dialogs. Previously if you pressed a button in a source properties dialog which caused it's widgets to redraw, the keyboard focus would be lost and you would need to leave and reenter the window sometimes twice to get it back. Once this plugin is installed, you will be automatically focused on the default button in the properties dialog if the widgets redraw and keyboard focus is lost.

The filters dialog for sources was previously not showing any filter name labels to screen readers, including the filter list items and the enable/disable checkboxes. This plugin resolves that, and goes on to turn each filter in the list into a checkbox, so you can arrow to a filter and press space to enable or disable it without a separate checkbox for every filter cluttering the tab order.

Similarly the sources list normally contains a visibility and a lock checkbox for every source, all of which end up in the tab order after every other control in the main window. With this plugin installed, only the checkboxes for the source you are focused on are shown, and they come directly after the list in the tab order, so you can arrow to a source and press tab once to reach its controls. This applies to any list in OBS or other plugins that embeds controls in its items, and can be turned off in the accessibility settings if you share OBS with someone who prefers seeing every checkbox at once.

Many fields throughout OBS have a visible label that screen readers can't find, either because the field is wrapped in a frame along with a button, or because the label contains formatting such as a help icon. The plugin names such fields after their labels, using the label's tooltip as the field's description. When one label sits before a group of controls, such as a source's name before its push to mute and push to talk settings in the audio settings, each control is named after that label followed by its own. Leaving a text field also no longer makes screen readers announce that its text was unselected before announcing the next control.

The hotkey settings are reorganized the same way. A tree of every hotkey sits above the hotkey fields, with OBS's own hotkeys under Core and the rest grouped under Scenes, Sources, Outputs and so on by the scene, source or output they belong to. Only the fields for the hotkey selected in the tree are shown, directly after the tree in the tab order. The search box and key filter at the top of the page filter the tree, hiding any branch with no matching hotkeys. This too is controlled by the list setting in the accessibility settings, and takes effect the next time the hotkey settings are opened.

In the hotkey settings, pressing shift+tab inside a hotkey field used to bind the shift key before moving focus, so moving backwards through the dialog would silently change your hotkeys. The plugin now holds a lone shift press back until it knows whether tab follows it. Pressing and releasing shift alone still binds shift as before. The icon only revert, clear, add and remove buttons next to each hotkey field are also labeled.

## Goals

Some of my future hopes for this plugin include:
* Volume meter events, allowing sound or speech notifications when volume of incoming audio changes.
* Potentially look into making custom browser docks properly accessible.
* Simple tone playback as well as sound files to make defining different audio per event a bit easier.
* Invisible interface allowing manipulation of sources and basic controls from any window.
* Various hotkey registrations to report status information.
* More efficient way of fixing QT dialogs that don't end up getting fixed in OBS itself, the event filter method we are using now can get a bit redundant.

## Feedback, contributions, etc

If you know of more areas within OBS that are not fully accessible or if you've discovered a bug with the plugin, please don't hesitate to open an issue with details. If you wish to contribute code, pull requests are welcome and appreciated!
