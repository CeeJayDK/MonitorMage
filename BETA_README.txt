MonitorMage - Read me
Development build 0.136.0 - split toning, display presets and matching screenshots

To compare two pictures of the same moment, open Settings, then Screenshots.
Check Also save the original for comparison and choose Save. See SCREENSHOTS.txt
for tips on comparing the files.

MonitorMage changes the colors and brightness of your screen. It stays near
the Windows clock so you can leave your chosen look on while using other apps.


REQUIREMENTS AND LIMITS

Use a 64-bit Windows PC running Windows 10 or Windows 11. HDR gamma currently
requires a supported NVIDIA display configuration; HDR on every graphics card
is not promised. The HDR tests so far used a GTX 1660 and LG OLED B2 on Windows 10.

Saturation and Channel mixer apply to all displays and can be skipped by some
fullscreen games. Windows Color filters remains a separate Windows setting.
Imported LUTs must describe separate red, green and blue curves; general 3D
color-grading LUTs are not supported. Gamut expansion is experimental; see
GAMUT_EXPANSION.txt before trying it.


GET STARTED

1. If MonitorMage is already running, right-click its icon near the Windows
   clock and choose Exit.
2. Extract the whole downloaded ZIP into a folder you can save files in,
   such as a folder inside Documents. Do not run it from inside the ZIP.
3. Open the extracted folder and double-click MonitorMage.exe. There is no
   installer, and you do not need to install .NET.
4. Choose Gentle contrast from the dropdown near the top of the window.
   On a fresh start, MonitorMage is on but its effects are off until you choose
   a look or turn an effect on.
5. Click Contrast curves on the left to see its controls. Move Contrast a
   little and compare the picture.
6. Click the power icon to turn MonitorMage's adjustments off, then on again
   to compare. You can also right-click the tray icon and choose Master power.

To keep your settings when moving to a new folder: exit MonitorMage, copy
MonitorMage.ini and your saved looks from the old presets folder to the new
folder, then open the new MonitorMage.exe. Settings are stored beside the app.

TRY SPLIT TONING

1. Choose Cool shadows and warm highlights from the top dropdown.
   Select Split toning under Effects. Scroll down if you need to.
2. Try Shadows at -0.25 and Highlights at 0.15. Dark areas take on a cool
   tint and bright areas look warmer. Double-click either slider to reset it.
3. Use Save as to keep your look. A look with split toning needs version
   0.136 or later.

REMEMBER A CORRECTION FOR ONE DISPLAY

1. Select the display below the graph, then choose HDR gamma.
2. Start with a saved correction preset. Check Remember preset for this
   display in HDR or SDR, depending on the current Windows display mode.
3. Choose a different saved preset or use Save as to create a separate one.
   Editing the same preset changes it everywhere you use that file.
4. Switch displays or change Windows HDR. MonitorMage remembers the preset
   for each display and mode you checked. In SDR the correction still needs
   Also apply when Windows HDR is off (SDR) to be turned on.
5. Uncheck Remember preset to return to the shared choice. Duplicate mode
   uses the shared choice because the screens share one adjustment.

OPEN, HIDE OR EXIT

- Left-click the MonitorMage icon near the clock to open the editor. If you
  cannot see it, click the small arrow near the clock to show hidden icons.
- The window's X hides the editor; MonitorMage keeps running in the tray.
- Right-click the tray icon and choose Exit to stop MonitorMage.
- To pin a look, choose a saved look, then right-click the tray icon and open
  Looks > Manage favorites > Add current look. You can keep three favorites.
  Pick one under Looks to switch to it. Removing a favorite keeps the saved look.
- Hover over an icon to see its short label. Tab moves between controls;
  Shift+Tab moves back. Small desktops get scrollbars when needed.

TRY AND SAVE A LOOK

1. Choose a look from the top dropdown. Try Gentle contrast, Warm glow,
   Grayscale or Red filter B&W.
2. Click an effect's name on the left to open its settings. Its switch turns
   that effect on or off. You can combine several effects.
3. Move a slider to adjust and turn on its effect. The small mark on each
   track shows its default value. Right-click or double-click to reset the
   value and keep the effect's on/off setting.
4. Click Save as, enter a name and save your new look.
5. Use Save to keep later changes to that look. With Autosave checked, changes
   are saved automatically. Leave it unchecked if you want to experiment
   without changing the saved look. Revert goes back to the saved settings.

Reset below an effect's name resets only that effect's settings.
In Custom curves, drag a point to change the curve. Double-click a point to
reset it, or right-click the graph to reset the whole selected curve.

To share a look, click Settings, then Preset folder, and find its saved file
under looks. Give that file to the other person. To add a shared look, put it
in your presets/looks folder and reopen the editor.

Export saves color curves only. Use the saved look file to share Saturation
and Channel mixer too. The graph also shows only the color curves.

MAKE A BLACK-AND-WHITE LOOK

1. Choose Red filter B&W from the look dropdown, or turn on Channel mixer.
2. Open Channel mixer on the left.
3. Adjust Red, Green and Blue. Increasing a color's contribution makes things
   of that color lighter in the black-and-white picture.
4. Compare with the power button, then use Save as to keep a look you like.

The mix is balanced so white stays white. Setting all three sliders to zero
uses the standard mix. Reset restores the default mix.
Saturation changes color strength: 0% is black and white, 100% leaves colors
unchanged, and higher values make colors stronger. Very strong settings can
lose detail in bright colors.
Saturation and Channel mixer affect all displays, even if you select just
one display for the other effects.

CHOOSE A DISPLAY AND USE HDR

1. If the display dropdown below the drawn monitor is unavailable, turn
   MonitorMage's power off temporarily.
2. Choose the display you want from that dropdown.
3. Turn MonitorMage's power back on.

If Windows duplicates the same picture on two screens, some adjustments must
change both together. They appear as a combined display in the dropdown.

The sun icon shows whether Windows HDR is on for the selected display.
Click it, or choose Windows HDR from the tray menu, to change that setting
where your display supports it.
HDR gamma under Corrections adjusts ordinary content while Windows HDR is
on. It normally pauses when HDR is off. Also apply in SDR mode lets you use
it with HDR off as well.

SET UP NIGHT LIGHT

Night light makes the picture warmer. MonitorMage's version works even when
Windows does not offer its own Night light option.

1. Open Night light under Corrections and turn its switch on.
2. Adjust Warmth to a comfortable level.
3. For automatic evening use, enable the schedule and set From and Until.
   Enter times in 24-hour form, for example 21:00 and 07:00.
4. Adjust Fade minutes if you want it to change gradually.
5. Use the display selector on this page and its inclusion checkbox to choose
   which displays receive Night light. Duplicated screens change together.

The switch next to Effects does the same thing as Bypass look. Use it to pause
or resume your creative effects while keeping Night light and monitor corrections.
Master power pauses MonitorMage's adjustments, including Night light.
Night light settings are kept separately from shared looks.
If Windows Night light is also on, the two warmth adjustments can add together.
Windows Color filters has its own switch under Corrections. It is a Windows
setting: use that switch or Windows Settings to turn it off. Closing MonitorMage
or using master power does not turn Windows Color filters off.

USE A DIFFERENT LOOK FOR A PROGRAM

1. Save the look you want to use for that program.
2. Click the diamond icon, or the profile text directly below it, to open
   Application profiles.
3. Check Automatically select application profiles.
4. Click Running programs to choose a program that is already open. If it is
   missing, try Background apps. Browse lets you select its program file.
5. Set Action to Use look, then choose your saved look under Look.
6. Click Add / update rule, then Apply.
7. Switch to that program. When you switch away, MonitorMage restores the look
   you were using before. The profile text below the diamond shows what is active.

Other Action choices can pause creative effects, pause MonitorMage, or pause
HDR gamma while that program is in front.

START WITH WINDOWS WITHOUT OPENING THE EDITOR

1. Open Settings using either gear icon.
2. Check Start with Windows to launch MonitorMage when you sign in.
3. Check Start minimized to start quietly in the tray.
4. Left-click the tray icon whenever you want to open the editor.

Your chosen look still applies when starting in the tray. The editor is loaded
when you open it, so you can leave MonitorMage running without opening a window.

Start minimized also applies when you open MonitorMage manually. If you move
MonitorMage to another folder, turn Start with Windows off and on again from
the new copy so Windows knows where to find it.

IF SOMETHING DOES NOT LOOK RIGHT

- Check that master power and the effect's own switch are both on. A saved
  look can have some or all effects switched off.
- If a game changes resolution, wait about three seconds. MonitorMage tries
  briefly to restore the color effects after the change.
- If colors still do not return, try Bypass look, then turn bypass off again.
  Its keyboard shortcut is shown in Settings and the tray menu.
- Some games' fullscreen modes ignore Saturation and Channel mixer, even
  when other effects work. Try the game's Borderless or Windowed option.
- Magnifier or another color-adjustment app may conflict with color effects.
  After changing or closing it, return to MonitorMage and try again.
- If the window stays too small after a resolution change, right-click its
  title bar and choose Restore. Scrollbars and Tab can help reach controls.
- For a color-effect problem, open Settings and click Color effect report.
  This saves and opens a local report; nothing is uploaded automatically.
  Read it before sharing, as it includes display details and program names.

Extra MonitorMage processes in Task Manager are normal. They help restore your
previous colors if the main app crashes. They start and stop automatically;
you only need to open MonitorMage.exe once.

See Test checklist.txt for short checks and what to include when reporting
a problem.



LICENSE AND PROJECT

LICENSE.txt contains the distribution terms. Keep it with copies of the app.
Project, releases and issue reports: https://github.com/CeeJayDK/MonitorMage

EXPERIMENTAL GAMUT EXPANSION

1. Turn Windows HDR on and choose your display below the graph.
2. Scroll down Effects and click Gamut expansion.
3. Set Strength to 25% and release the slider.
4. Use the Effects switch to compare, then Save as to keep your look.

This changes all content on that HDR display and pauses in SDR. It needs a
compatible driver and display color profile outside clone mode. Other HDR
calibration profiles are kept, so expansion may remain paused.
Read GAMUT_EXPANSION.txt for the short guide and current limits.

AUTOMATIC RECOVERY

MonitorMage rechecks your look when displays change, after waking, and when
a fullscreen program starts or ends. If a display is temporarily unavailable,
it waits for it instead of turning master power off or moving the look to an
unrelated display. See RECOVERY_TESTS.txt for the remaining visual checks.

EFFECTS SIDEBAR

Click the Corrections or Effects heading to fold or unfold the list. If a
list is too long, click its up/down bars or hover over it and scroll with
the mouse wheel. The arrow keys also keep the selected effect in view.

SRGB CLAMP (EXPERIMENTAL)

Use this when ordinary pictures and games look too colorful on a wide-gamut
monitor. It makes that display behave more like an sRGB screen.

1. Use one display, or choose Extend in Windows. Cloned displays are not yet
   supported by this correction.
2. In the editor, choose the display below the graph. Turn Windows HDR off.
3. Select sRGB clamp under Corrections. Start with Display report (EDID).
4. Use your monitor's native color mode, then turn the correction on.
5. If its reported gamut is wrong, choose a matching gamut or use a measured
   RGB matrix ICC profile for that monitor. ICC import reads its color range;
   it does not import its gamma or white-balance calibration. An ICC profile
   is a file describing a monitor's colors.

Do not also enable an sRGB clamp in another tool or in the monitor itself.
Display P3 and Adobe RGB are manual choices, not measurements of your screen.
This first version uses the existing white balance and gamma adjustment.
It pauses in HDR or automatically managed color modes and preserves another
active hardware calibration profile instead of replacing it.

These settings are remembered for the selected display, outside shared looks.
Bypass look keeps the correction; master power turns it off. Turning it off
or exiting restores the previous profile and gamma adjustment. Screenshots
keep their image colors; the panel's gamut compensation is not baked in.

While a hardware color profile is active, slider changes apply when released.
The graph still previews the change while dragging.

Turning the sRGB clamp or master power off now leaves the editor responsive
while Windows finishes restoring and checking your previous colors.
