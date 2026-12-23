# MonitorMage

MonitorMage is a small Windows tray app for changing the colors and brightness
of your screen. You can combine effects, save your own looks and switch looks
automatically when you use different programs.

I wanted a tool I could leave running quietly while working, gaming or watching
movies. MonitorMage uses existing Windows color controls, so it does not need
to inject shaders into games. My aim is to keep it small and efficient.

**[Download Beta 2](https://github.com/CeeJayDK/MonitorMage/releases/tag/v0.133.1-beta.2)**
· [Report a problem](https://github.com/CeeJayDK/MonitorMage/issues)
· [Step-by-step guide](https://github.com/CeeJayDK/MonitorMage/blob/v0.133.1-beta.2/BETA_README.txt)

The public download is **Beta 2**. [See what changed in the development build](#development-build). I would appreciate feedback, especially from people using
different graphics cards, displays and games.

<img src="docs/screenshots/curves.png" alt="MonitorMage editor with Custom curves and separate RGB lines" width="960">

*The editor with example curve settings. Click an effect's name to open its controls.*

## Get started

1. Open the [beta release page](https://github.com/CeeJayDK/MonitorMage/releases/tag/v0.133.1-beta.2)
   and download **MonitorMage-0.133.1-beta2.zip** under **Assets**.
   The source-code ZIP is for building the program yourself.
2. Extract the whole ZIP into a folder you can save files in, such as Documents.
3. Double-click **MonitorMage.exe**. There is no installer or .NET requirement.
4. Choose **Gentle contrast** from the dropdown near the top.
5. Click **Contrast curves** on the left and try its slider.
6. Click the power icon to compare with your previous colors.

On the first run, master power is on and the individual effects are off until
you choose a look, use an effect's switch, or move one of its sliders. Click an
effect's name to open its settings.

## What can it do?

| Control | What it does |
| --- | --- |
| Contrast curves | Makes dark and bright tones stand apart, using a smooth curve. |
| Color balance | Adjusts red, green, blue, warmth and tint. |
| Midtone gamma | Makes the middle tones brighter or darker. |
| Levels and Shadows/highlights | Adjusts the dark and bright parts of the picture. |
| Custom curves | Lets you shape the overall curve or each color separately. |
| Imported 1D LUT | Loads color curves saved by other tools. |
| Saturation | Makes colors weaker or stronger. |
| Channel mixer | Makes black-and-white looks with control over how light each color becomes. |
| HDR gamma | Adjusts ordinary content while Windows HDR is on. |
| Night light | Makes the picture warmer, manually or on a schedule. |

Example looks include **Warm glow**, **Cool evening**, **Grayscale** and
**Red filter B&W**. You can combine effects and drag the supported effects into
a different order.

## Save a look and make comparisons

1. Choose a look and adjust it.
2. Click **Save as** to give your own look a name.
3. Use **Save** to keep later changes. Check **Autosave** if you want changes
   saved as you make them. Leave it off when experimenting.
4. Use **Revert** to return to the saved look. **Reset** below an effect's name
   resets only that effect.

Right-click or double-click a slider to reset that value. In Custom curves,
double-click a point to reset it, or right-click the graph to reset the selected curve.

The **Effects** switch and **Bypass look** pause creative effects while keeping
corrections such as Night light. The power button pauses MonitorMage's adjustments together. You can set
a global bypass shortcut in **Settings**; the tray menu also shows that shortcut.

To share a look, open **Settings > Preset folder** and find its file in
**presets/looks**. Put a shared look in that folder and reopen the editor to use it.

## Give a program its own look

1. Save a look for the program.
2. Click the diamond icon to open **Application profiles**.
3. Check **Automatically select application profiles**.
4. Click **Running programs** to choose a program that is open, or use **Browse**.
5. Set **Action** to **Use look**, then choose the saved look.
6. Click **Add / update rule**, then **Apply**.

When you switch away from that program, MonitorMage returns to your previous
look. Other actions can pause effects, pause HDR gamma or pause MonitorMage.

<img src="docs/screenshots/profiles.png" alt="Application profiles window showing example rules for a game and an HDR player" width="620">

*Example application rules. Your own programs and looks appear here.*

## Warmer colors in the evening

1. Open **Night light** under Corrections and turn it on.
2. Adjust **Warmth**.
3. Check **Use schedule** and enter **From** and **Until** times in 24-hour form.
4. Set **Fade minutes** for a gradual change.
5. Choose which displays receive it using **Use on this display**.

<img src="docs/screenshots/night-light.png" alt="Night light controls for warmth, fade time, schedule and display selection" width="960">

## Leave it running in the tray

- Left-click the tray icon to open the editor.
- The editor's **X** hides the window. To stop the app, right-click its tray icon
  and choose **Exit**.
- In **Settings**, check **Start with Windows** and **Start minimized** to start
  quietly when you sign in. Your saved look works before you open the editor.
- Settings are saved in **MonitorMage.ini** beside the app. Keep that file and
  your **presets** folder if you move the program.

Extra MonitorMage processes in Task Manager help restore your previous colors
if the main app crashes. You only need to start MonitorMage.exe once.

## Requirements and current limits

- A 64-bit Windows PC running Windows 10 or Windows 11.
- HDR gamma currently requires a supported **NVIDIA** display configuration.
  My HDR testing so far has used a GTX 1660 and LG OLED B2 on Windows 10.
- Saturation and Channel mixer affect **all displays**. Some fullscreen games
  skip these effects; try the game's Borderless or Windowed mode if needed.
- Other effects use the selected display group. Duplicated displays can share
  adjustments. Night light has its own display choices.
- Windows Color filters is a separate Windows setting. MonitorMage's power
  button and Exit do not turn that Windows feature off.
- Import and export support **1D LUTs**, which describe separate RGB curves.
  The graph and LUT export show the separate RGB curves, not matrix effects.

Hardware testing is ongoing. The [test checklist](https://github.com/CeeJayDK/MonitorMage/blob/v0.133.1-beta.2/BETA_CHECKLIST.txt) has short
checks you can try. If something goes wrong, [open an issue](https://github.com/CeeJayDK/MonitorMage/issues)
with what you did, what happened, the app version, Windows version, graphics
card and display setup. Please read any diagnostic report before sharing it;
it can contain display details and program names. Reports are not uploaded automatically.

## Save a screenshot with your look

Press **Ctrl+Shift+Print Screen** or choose **Take screenshot** from the tray
menu. On an HDR display, MonitorMage can save both an HDR PNG and an SDR copy
for sharing. See the [screenshot guide](https://github.com/CeeJayDK/MonitorMage/blob/v0.133.1-beta.2/SCREENSHOTS.txt) for the settings.

## Experimental gamut expansion

**Gamut expansion** makes colors
richer on the selected HDR display while aiming to keep grays unchanged.
Turn Windows HDR on, scroll down the Effects list, open **Gamut expansion**,
and try **25%**. Release the slider to apply the change.

This first version affects all content on that display, pauses in SDR, and
needs a compatible driver and display color profile outside clone mode.
See the [short guide](https://github.com/CeeJayDK/MonitorMage/blob/v0.133.1-beta.2/GAMUT_EXPANSION.txt) for its current limits.

## Automatic recovery

MonitorMage rechecks adjustments after display changes, waking and fullscreen
transitions. If a display is temporarily unavailable, master power stays requested
and the look waits for that display. A rejected adjustment can be followed by a
valid edit without toggling power.

See [the short checklist](https://github.com/CeeJayDK/MonitorMage/blob/v0.133.1-beta.2/RECOVERY_TESTS.txt) to try these transitions on your setup.

## Effects sidebar

Click the Corrections and Effects headings to fold their lists.
Folding a list keeps its adjustments running. If the list has more rows than the space
allows, use the small up/down bars or the mouse wheel. Arrow-key navigation also
keeps the selected effect in view.

## Experimental sRGB clamp

Use **sRGB clamp** under Corrections to keep ordinary colors
natural on a wide-gamut display in SDR mode. Choose the display, then use its
reported gamut, a manual gamut, or a matrix ICC profile. Its settings stay with
that display, outside shared looks. It currently needs a single display or
Extend mode and pauses in HDR. Physical display comparisons are still needed.

## Development build

The source here is **0.156.0**. The download above still gives you Beta 2.
Here are some of the changes I’m testing since that release.

- Pin favorite looks in the tray menu and change looks without opening the editor.
- Adjust contrast, pivot, shadows and highlights together in **Contrast curves**.
- Try [keyboard shortcuts, commands and the optional browser remote](CONTROLS.txt).
- Compare gradients in **MonitorMage Display Tests** and try dithering on supported NVIDIA displays.
- Read the [Virtual HDR guide](VIRTUAL_HDR.txt) before changing display settings. It includes steps to undo the changes.
- Save [screenshots](SCREENSHOTS.txt) in **Pictures > Monitor Mage** by default.

## Build from source

See [BUILDING.md](BUILDING.md) for the build requirements and commands.
You do not need the source code or developer tools to use the beta download.

The **0.133.1** Beta 2 package contains the **0.133.0** executable.

## Credits

Thanks to [kaeldrin-gh's HDR Gamma Fix](https://github.com/kaeldrin-gh/HDR-Gamma-Fix)
for inspiring MonitorMage, and to [Dylan Raga](https://github.com/dylanraga/win11hdr-srgb-to-gamma2.2-icm)
for the SDR gamma research behind that work. I used
[HDRTray](https://github.com/res2k/HDRTray) as a reference for the Windows HDR switch,
and [novideo_srgb](https://github.com/ledoge/novideo_srgb) and
[msovideo_srgb](https://github.com/guzenco/msovideo_srgb) as references for gamut clamping.

MonitorMage saves SDR and HDR screenshots with [fpnge](https://github.com/veluca93/fpnge)
at level 4 on supported CPUs. For compatibility it also includes [fpng](https://github.com/richgel999/fpng),
[stb_image_write](https://github.com/nothings/stb), and the
[HDR PNG writer from ReShade](https://github.com/crosire/reshade/blob/main/deps/stb_image/stb_image_write_hdr_png.h),
including an HDR color profile contributed by ledoge. The source tree also
includes [OpenColorIO](https://github.com/AcademySoftwareFoundation/OpenColorIO)
LUT samples and test files. See [Third-party notices](THIRD_PARTY_NOTICES.txt)
for component credit, licenses, and provenance.

## License

The [license](LICENSE.txt) allows use and free distribution under its terms.
Paid distribution needs separate permission. Please keep the full license with
copies of the software and read it before redistributing a modified version.

Made by [CeeJay.dk](https://CeeJay.dk).
