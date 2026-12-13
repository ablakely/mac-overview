# Touchégg integration

MacOverview supports the Touchégg `RUN_COMMAND` action through its
single-instance `mac-overview --toggle` command. Add a gesture to the existing
`<application name="All">` section of `~/.config/touchegg/touchegg.conf` (or
configure it with Touché):

```xml
<gesture type="SWIPE" fingers="3" direction="UP">
  <action type="RUN_COMMAND">
    <repeat>false</repeat>
    <command>mac-overview --toggle</command>
    <on>end</on>
  </action>
</gesture>
```

This is an optional snippet, not a replacement configuration. Keep existing
workspace gestures and remove or change any conflicting three-finger-up
binding yourself. MacOverview does not edit Touchégg configuration.

Touchégg executes commands at the configured gesture threshold. It does not
provide continuous finger position to MacOverview, so this binding opens or
dismisses the overview after recognition; it does not produce a finger-tracked
transition. Touchégg custom animations remain under Touchégg's control.

MacOverview fades its window in and out over 180 ms using GTK's frame clock.
The transition follows the desktop's `gtk-enable-animations` setting. When
animations are disabled, opening and closing happen immediately. Escape and
successful workspace/window actions use the same close transition.

The optional gesture was checked against Touchégg's documented XML
`RUN_COMMAND` action and its `on` setting. The isolated i3 smoke test covers
the command's single-instance toggle and re-open behavior; testing a real
touchpad gesture remains a device-level qualification task.
