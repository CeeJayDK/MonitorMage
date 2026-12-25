MonitorMage - Read me
Development build 0.162.0 - Lower memory use

RECOVER YOUR EDITS

1. If Windows signs you out with unsaved edits, open MonitorMage again.
2. Open the look or correction list and choose the copy starting with
   Recovered. Your original stays available. Use Save as to rename the copy.
3. If another program canceled sign-out, you can keep editing as usual.
   A recovery copy may already be in the folder.

If MonitorMage cannot confirm your colors were restored on exit, it will
tell you the next time you open the editor. Include reports/restoration.log
when reporting the problem.

DISPLAY TESTS

1. Open Corrections > Dithering and click Test modes.
2. Click a pattern or use its shortcut. Try Disabled, then Temporal.
3. Click Use to keep your choice or Cancel to go back.

The editor and the full-screen test now use the same high-precision
gradients when available. Put the editor on the screen you are testing.

CONTRAST CURVES

1. Open Contrast curves and try +20% Contrast.
2. Move Pivot right to brighten or left to darken. At 0% Contrast,
   Pivot has no effect.
3. Adjust Shadows and Highlights separately. Set either to 0% to leave
   that part of the curve alone. The dashed amber line shows the curve
   before those two adjustments.
4. Right-click or double-click a slider to reset just that slider.
   Reset in the top right of the page resets all four sliders.

Open CONTROLS.txt to set up a Windows shortcut. To try the phone remote,
open Settings > Remote... It stays off until you start pairing.

Press Ctrl+Shift+Print Screen to save a PNG in Pictures > Monitor Mage.
Pictures now save faster, most of all HDR pictures.
The shutter sounds after a successful save. Choose a different folder in
Settings > Screenshots if you prefer.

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

VIRTUAL HDR (EXPERIMENTAL)

Want to try HDR games on an SDR screen? Read VIRTUAL_HDR.txt first.
1. Under Corrections, click HDR to SDR, then Virtual HDR Setup...
2. Choose the screen and connection. You can review the setup or remove
   a previous setup. Turn Windows HDR off before installing or removing it.
3. Follow the prompts and restart Windows. To use SDR temporarily, simply
   turn Windows HDR off. You can leave the setup installed.

If you already use CRU for custom resolutions, follow method B in
VIRTUAL_HDR.txt to keep your settings.

HDR TO SDR (EXPERIMENTAL)

Only try this if your SDR screen already receives an HDR signal and the
picture looks washed out. Leave it off on a TV or monitor that shows HDR
normally. This feature does not enable HDR in Windows or in games.

1. Use one display or Extend mode. Select the SDR screen below the graph.
2. Under Corrections, choose HDR to SDR. Start with sRGB. Choose Display P3
   or Adobe RGB only if your monitor is set to that color mode.
3. Turn on HDR to SDR. Check that gray stays gray and bright areas still
   show detail. Turn it off again to compare.

MonitorMage remembers this choice for the selected screen. It pauses the
correction when Windows HDR is off. While converting, it skips HDR gamma
and Gamut expansion. Bypass look keeps the correction on. Screenshots omit
the correction so you can share them with people using other screens.

If you used my original Samsung Virtual HDR test profile, MonitorMage can
take over while HDR to SDR is on. Turning it off or exiting brings back
the saved profile, so the picture may still look corrected. Other HDR
profiles stay in place and the conversion pauses. You can still use
independent controls such as Dithering.

FIND THE EDITOR ON ANOTHER SCREEN

1. Click the MonitorMage icon near the clock on the screen you want to use.
   If the editor is on another screen, it will move to this one.
2. With the editor active, press Windows + Shift + Left or Right to move
   between screens. Windows + Left or Right snaps it to a side instead.
3. To change which screen you adjust, use the list below the graph.
   Moving the window alone keeps the same screen selected.

DP means DisplayPort. [Virtual HDR] marks a connection where MonitorMage
recognizes its Virtual HDR setup. Custom settings made with other tools may
have no label. Check the sun icon to see whether Windows HDR is on.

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
a fullscreen program starts or ends. If your selected screen disconnects and only one
screen remains, MonitorMage follows it. When your preferred screen returns,
MonitorMage switches back unless you picked a different screen. If several
other screens remain, choose one below the graph. See RECOVERY_TESTS.txt for the remaining visual checks.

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
   The list describes the monitor. The target is always sRGB. EDID reads
   the monitor's own description and uses it to calculate the correction.
   To see the full native range, turn the clamp off.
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


COMPARE TWO SCREENS

1. Open Settings and click Display tests... or run MonitorMage Display
   Tests.exe directly. The patterns leave your display settings alone.
2. Press M to show the same page on all screens. Press Tab to move to
   the next screen alone. For an SDR comparison, turn Windows HDR off
   on both screens first. Use native resolution with no TV overscan.
3. Click a page at the top or press its number. Space advances one page.
   Click the buttons at the bottom or use their keyboard shortcuts.
   H hides or restores labels. Click anywhere to show them again.
   Click Exit or press Esc to close the viewer.

1  Black levels. Find the lowest number you can see against black.
2  White levels. Find the highest number you can see against white.
3  Gamma. Look straight at the screen. Step back until the lines blend
   together. Which patch blends into each row? Read its number below.
   A match near 2.2 in the middle row is a useful starting point for SDR.
   This is a visual estimate. Sharpness, scaling and room light can
   change what you see.
4  Grayscale ramp. Compare the upper gradient with the 16 steps below.
   Look for missing shades, abrupt jumps or unwanted color.

Use the actual viewer for gamma. Resizing a screenshot changes the lines.
Compare one pattern at a time and turn off automatic contrast.

SMOOTHER GRADIENTS (EXPERIMENTAL, NVIDIA)

Dithering can hide visible steps in skies, shadows and other smooth shades.
It adds a tiny pattern that can also look grainy or flicker. Choose what
looks best from your usual viewing distance.

1. Select the screen below the graph. Use one display or Extend mode.
   Open Corrections > Dithering. Leave the switch off while choosing a
   starting mode if you want to keep your current picture until the test.
2. Start with 8-bit temporal. Move the editor onto the selected screen.
   Current shows what NVIDIA reports for that screen. Turn on Dithering
   and master power to apply Mode. With the correction off you can choose
   a mode for testing without changing your picture.
   Output depth controls the signal sent to the screen. The bits in Mode
   set the dithering target. A 10-bit signal can use 6-bit temporal.
   Check smooth skies and dark scenes for bands, shimmer or grain.
   Look for bands in the three gray gradients as you switch Dithering on
   and off. Click Test modes for a more precise full-screen comparison.
   Look for steps, fine noise and shimmer, especially in the darkest strip.
   If you see "8-bit preview", use Test modes for a finer gradient.
3. Click any option at the top or use its shortcut.
   Press Space for the next mode, D to change the number of bits, or 1 to 5
   to try different patterns. Press 0 for Driver auto or X for Disabled.
   Press Esc to return to your previous setting.
4. To compare without seeing names, choose Mode and Compare with, then
   click Blind A/B. The test shuffles the two names each time. Press A or B
   to choose a side, or Space to switch. Click Reveal names or press Enter.
5. Click Use or press Enter with a name visible to save that mode and enable Dithering.
   Keep MonitorMage's main power on to use it. Changing windows or waiting
   three minutes cancels the test. Keep MonitorMage Display Tests.exe next
   to MonitorMage.exe.

MonitorMage remembers separate choices for SDR and HDR on each connection.
Turning the correction off restores the previous driver setting. Choosing
Disabled with the switch on asks the driver to stop dithering. Bypass look
leaves corrections running. Avoid changing driver settings in another tool
during the comparison. Available modes depend on your NVIDIA driver.

CHOOSE THE OUTPUT DEPTH (NVIDIA)

1. Select the screen below the graph. Use one screen or Extend mode.
2. Open Corrections > Dithering > Output depth... The number at the top
   shows how many bits per color (bpc) your graphics card is sending.
   Your screen may use fewer bits internally.
3. Note the selected option. Choose a different depth and click Try for
   20 seconds. The driver may offer settings your screen cannot show.
4. If the picture goes blank or looks broken, wait for the previous setting
   to return. You can also press Esc or click Revert. Leave cables, HDR
   and other display settings alone during the test.
5. If the picture is stable, click Keep. Take as long as you like to check
   the gradients. For a test without NVIDIA dithering, choose Disabled
   under Mode and turn the Dithering switch on.
6. To go back, open Output depth... again and choose your original option.
   Driver auto lets NVIDIA choose. Confirm with Keep.

Output depth changes the driver directly. Turning MonitorMage off or closing
it does not undo a choice you kept. If the picture does not come back, use
another working screen to restore the previous depth in NVIDIA Control Panel.
